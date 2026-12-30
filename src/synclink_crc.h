#ifndef SYNCLINK_CRC_H
#define SYNCLINK_CRC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* CRC-16/CCITT-FALSE: poly=0x1021, init=0xFFFF, "123456789" -> 0x29B1。
 * data 必须指向至少 len 字节；len 为 0 时可为 NULL。 */
static inline uint16_t synclink_crc16_byte(uint16_t crc, uint8_t byte)
{
    uint32_t x = (uint32_t)(crc >> 8) ^ byte;
    x ^= x >> 4;
    return (uint16_t)(((uint32_t)crc << 8) ^ (x << 12) ^ (x << 5) ^ x);
}

uint16_t synclink_crc16_update(uint16_t crc, const uint8_t *data, size_t len);
uint16_t synclink_crc16(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
#endif
