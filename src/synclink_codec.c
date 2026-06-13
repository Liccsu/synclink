/**
 * synclink_codec.c - 帧编解码与接收状态机实现
 */
#include "synclink_codec.h"
#include "synclink_crc.h"

int synclink_encode_frame(uint8_t *out, uint16_t out_size,
                          synclink_frame_type_t type, uint8_t seq,
                          const uint8_t *payload, uint16_t len)
{
    uint16_t total = (uint16_t)(SYNCLINK_FRAME_OVERHEAD + len);
    uint16_t crc;
    uint16_t i;

    if (out == NULL || (payload == NULL && len > 0)) {
        return SYNCLINK_ERR_NULL;
    }
    if (total > out_size) {
        return SYNCLINK_ERR_OVERFLOW;
    }

    out[0] = SYNCLINK_SOF0;
    out[1] = SYNCLINK_SOF1;
    out[2] = (uint8_t)type;
    out[3] = seq;
    out[4] = (uint8_t)(len & 0xFF);        /* LEN 小端 */
    out[5] = (uint8_t)((len >> 8) & 0xFF);
    for (i = 0; i < len; i++) {
        out[6 + i] = payload[i];
    }

    /* CRC 覆盖 TYPE..PAYLOAD，即 out[2 .. 6+len-1] */
    crc = synclink_crc16(&out[2], (uint16_t)(4 + len));
    out[6 + len]     = (uint8_t)(crc & 0xFF);        /* CRC 小端 */
    out[6 + len + 1] = (uint8_t)((crc >> 8) & 0xFF);

    return (int)total;
}

void synclink_decoder_init(synclink_decoder_t *dec, synclink_frame_cb cb, void *user)
{
    if (dec == NULL) {
        return;
    }
    dec->state = SL_RX_SOF0;
    dec->type  = 0;
    dec->seq   = 0;
    dec->len   = 0;
    dec->idx   = 0;
    dec->rx_crc = 0;
    dec->cb    = cb;
    dec->user  = user;
}

/* 处理单字节，推进状态机 */
static void decoder_step(synclink_decoder_t *dec, uint8_t b)
{
    switch (dec->state) {
    case SL_RX_SOF0:
        if (b == SYNCLINK_SOF0) {
            dec->state = SL_RX_SOF1;
        }
        break;

    case SL_RX_SOF1:
        if (b == SYNCLINK_SOF1) {
            dec->state = SL_RX_TYPE;
        } else if (b == SYNCLINK_SOF0) {
            /* 连续 0xAA，停在等待 SOF1（处理 0xAA 0xAA 0x55 情况） */
            dec->state = SL_RX_SOF1;
        } else {
            dec->state = SL_RX_SOF0;
        }
        break;

    case SL_RX_TYPE:
        dec->type = b;
        dec->state = SL_RX_SEQ;
        break;

    case SL_RX_SEQ:
        dec->seq = b;
        dec->state = SL_RX_LEN_LO;
        break;

    case SL_RX_LEN_LO:
        dec->len = b;
        dec->state = SL_RX_LEN_HI;
        break;

    case SL_RX_LEN_HI:
        dec->len |= (uint16_t)((uint16_t)b << 8);
        if (dec->len > SYNCLINK_RX_PAYLOAD_SIZE) {
            /* 长度超出缓冲，丢弃并重新寻找帧头 */
            dec->state = SL_RX_SOF0;
        } else {
            dec->idx = 0;
            dec->state = (dec->len == 0) ? SL_RX_CRC_LO : SL_RX_PAYLOAD;
        }
        break;

    case SL_RX_PAYLOAD:
        dec->payload[dec->idx++] = b;
        if (dec->idx >= dec->len) {
            dec->state = SL_RX_CRC_LO;
        }
        break;

    case SL_RX_CRC_LO:
        dec->rx_crc = b;
        dec->state = SL_RX_CRC_HI;
        break;

    case SL_RX_CRC_HI:
        dec->rx_crc |= (uint16_t)((uint16_t)b << 8);
        {
            /* 重建 TYPE/SEQ/LEN 头 + payload 计算 CRC */
            uint8_t hdr[4];
            uint16_t crc;
            hdr[0] = dec->type;
            hdr[1] = dec->seq;
            hdr[2] = (uint8_t)(dec->len & 0xFF);
            hdr[3] = (uint8_t)((dec->len >> 8) & 0xFF);
            crc = synclink_crc16(hdr, 4);
            crc = synclink_crc16_update(crc, dec->payload, dec->len);
            if (crc == dec->rx_crc && dec->cb != NULL) {
                dec->cb(dec->user, (synclink_frame_type_t)dec->type,
                        dec->seq, dec->payload, dec->len);
            }
            /* 无论 CRC 是否通过，回到寻找帧头状态 */
            dec->state = SL_RX_SOF0;
        }
        break;

    default:
        dec->state = SL_RX_SOF0;
        break;
    }
}

void synclink_decoder_feed(synclink_decoder_t *dec, const uint8_t *data, uint16_t len)
{
    uint16_t i;
    if (dec == NULL || data == NULL) {
        return;
    }
    for (i = 0; i < len; i++) {
        decoder_step(dec, data[i]);
    }
}
