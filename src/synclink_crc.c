#include "synclink_crc.h"

/* 一次展开 8 次移位，用 x 的高半字节折叠反馈，不占查找表空间。 */
uint16_t synclink_crc16_update(uint16_t crc, const uint8_t *data, size_t len)
{
    while (len--) {
        crc = synclink_crc16_byte(crc, *data++);
    }
    return crc;
}

uint16_t synclink_crc16(const uint8_t *data, size_t len)
{
    return synclink_crc16_update(0xFFFFu, data, len);
}
