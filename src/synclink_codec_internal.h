#ifndef SYNCLINK_CODEC_INTERNAL_H
#define SYNCLINK_CODEC_INTERNAL_H

#include "synclink_codec.h"

/* 常见单字节输入只需一次边界检查和存储，遇到定界符或异常再进入完整路径。 */
static inline bool sl_push_byte(synclink_decoder_state_t *dec, uint8_t *buffer,
                                uint16_t capacity, uint8_t byte)
{
    if (byte && dec->receiving && !dec->active && dec->used < capacity) {
        buffer[dec->used++] = byte;
        return true;
    }
    return false;
}

/* 独立编解码器和链路共用同一条解析路径，buffer 可存放去掉定界符的最大帧。 */
int sl_decode(synclink_decoder_state_t *state, uint8_t *buffer, uint16_t limit,
              const uint8_t *data, size_t len, synclink_frame_cb callback, void *user);

#endif
