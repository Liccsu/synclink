#include "synclink_codec_internal.h"
#include "synclink_crc.h"
#include <string.h>

/* 每段最多 254 个非零字节。code 指向本段尚未回填的长度。 */
typedef struct {
    uint8_t *code;
    uint8_t *next;
} cobs_writer_t;

static void cobs_put(cobs_writer_t *w, uint8_t byte)
{
    if (byte) {
        *w->next++ = byte;
        if (w->next - w->code < 255) {
            return;
        }
    }
    *w->code = (uint8_t)(w->next - w->code);
    w->code = w->next++;
}

int synclink_encode_frame(uint8_t *out, size_t capacity, synclink_frame_type_t type,
                          const uint8_t *body, size_t len, size_t *written)
{
    if (!out || !written || (!body && len != 0)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (len > 65273u || capacity < SYNCLINK_FRAME_SIZE(len)) {
        return SYNCLINK_ERR_OVERFLOW;
    }
    if (type != SYNCLINK_FRAME_DATA && type != SYNCLINK_FRAME_CMD && type != SYNCLINK_FRAME_ACK) {
        return SYNCLINK_ERR_TYPE;
    }

    out[0] = 0;
    out[2] = (uint8_t)type;
    cobs_writer_t w = {out + 1, out + 3};
    uint16_t crc = synclink_crc16_byte(0xFFFFu, out[2]);
    /* TYPE、正文和 CRC 总共不足 254 字节时，COBS 只需回填零字节的位置。 */
    if (body == out + 3 && len < 251u) {
        for (size_t i = 0; i < len; ++i) {
            uint8_t byte = body[i];
            crc = synclink_crc16_byte(crc, byte);
            if (!byte) {
                *w.code = (uint8_t)(w.next - w.code);
                w.code = w.next;
            }
            ++w.next;
        }
    } else {
        for (size_t i = 0; i < len; ++i) {
            crc = synclink_crc16_byte(crc, body[i]);
            cobs_put(&w, body[i]);
        }
    }
    cobs_put(&w, (uint8_t)crc);
    cobs_put(&w, (uint8_t)(crc >> 8));
    *w.code = (uint8_t)(w.next - w.code);
    *w.next++ = 0;
    *written = (size_t)(w.next - out);
    return SYNCLINK_OK;
}

void synclink_decoder_reset(synclink_decoder_t *decoder)
{
    if (decoder) {
        decoder->state = (synclink_decoder_state_t){0};
    }
}

/* 输出位置始终落后于输入，分片帧可在同一缓冲区内解码。 */
static int decode_packet(uint8_t *raw, const uint8_t *src, size_t size, uint16_t limit,
                         synclink_frame_cb callback, void *user)
{
    size_t n = 0;
    while (size) {
        uint8_t code = *src++;
        --size;
        size_t run = code - 1u;
        if (run > size) {
            return SYNCLINK_ERR_FRAME;
        }
        size -= run;
        while (run--) {
            raw[n++] = *src++;
        }
        if (code != 255 && size) {
            raw[n++] = 0;
        }
    }
    if (n < 3) {
        return SYNCLINK_ERR_FRAME;
    }
    if (n - 3 > limit) {
        return SYNCLINK_ERR_OVERFLOW;
    }
    uint16_t crc = (uint16_t)(raw[n - 2] | ((uint16_t)raw[n - 1] << 8));
    if (synclink_crc16(raw, n - 2) != crc) {
        return SYNCLINK_ERR_CRC;
    }
    if (raw[0] < SYNCLINK_FRAME_DATA || raw[0] > SYNCLINK_FRAME_ACK) {
        return SYNCLINK_ERR_TYPE;
    }
    return callback(user, (synclink_frame_type_t)raw[0], raw + 1, n - 3);
}

int synclink_decoder_feed(synclink_decoder_t *dec, const uint8_t *data, size_t len,
                          synclink_frame_cb callback, void *user)
{
    if (!dec || (!data && len != 0) || !callback) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (len == 1 && sl_push_byte(&dec->state, dec->buffer, sizeof(dec->buffer), *data)) {
        return SYNCLINK_OK;
    }
    return sl_decode(&dec->state, dec->buffer, SYNCLINK_RX_PAYLOAD_SIZE,
                     data, len, callback, user);
}

int sl_decode(synclink_decoder_state_t *dec, uint8_t *buffer, uint16_t limit,
              const uint8_t *data, size_t len, synclink_frame_cb callback, void *user)
{
    const size_t capacity = SYNCLINK_FRAME_SIZE(limit) - 2u;
    if (dec->active) {
        return SYNCLINK_ERR_BUSY;
    }
    dec->active = true;
    int result = SYNCLINK_OK;
    while (len) {
        /* 分片帧在读到定界符时解码，连续分隔符无需搜索或复制。 */
        if (!*data) {
            dec->receiving = true;
            if (dec->used) {
                size_t total = dec->used;
                dec->used = 0;
                int rc = decode_packet(buffer, buffer, total, limit, callback, user);
                if (!result) result = rc;
            }
            ++data;
            --len;
            continue;
        }
        const uint8_t *end = memchr(data, 0, len);
        size_t n = end ? (size_t)(end - data) : len;
        if (dec->receiving) {
            int rc = SYNCLINK_OK;
            if (n > capacity - dec->used) {
                dec->used = 0;
                dec->receiving = false;
                rc = SYNCLINK_ERR_OVERFLOW;
            } else if (end && !dec->used) {
                /* 完整帧直接从调用方缓冲解码，省去分片拼接。 */
                rc = decode_packet(buffer, data, n, limit, callback, user);
            } else {
                memcpy(buffer + dec->used, data, n);
                dec->used = (uint16_t)(dec->used + n);
                if (end) {
                    /* 本次追加了末段。下一轮直接处理已经找到的分隔符。 */
                    len -= n;
                    data = end;
                    continue;
                }
            }
            if (result == SYNCLINK_OK) {
                result = rc;
            }
        }
        if (!end) {
            break;
        }
        dec->receiving = true;
        data = end + 1;
        len -= n + 1;
    }
    dec->active = false;
    return result;
}
