/**
 * synclink_crc.c - CRC-16/CCITT-FALSE 查表实现
 */
#include "synclink_crc.h"

/* 高半字节查表：poly=0x1021。每次处理 4 bit，表小（16 项）省 Flash */
static const uint16_t kCrcTable[16] = {
    0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
    0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF
};

uint16_t synclink_crc16_update(uint16_t crc, const uint8_t *data, uint16_t len)
{
    uint16_t i;
    for (i = 0; i < len; i++) {
        uint8_t b = data[i];
        crc = (uint16_t)((crc << 4) ^ kCrcTable[((crc >> 12) ^ (b >> 4)) & 0x0F]);
        crc = (uint16_t)((crc << 4) ^ kCrcTable[((crc >> 12) ^ (b & 0x0F)) & 0x0F]);
    }
    return crc;
}

uint16_t synclink_crc16(const uint8_t *data, uint16_t len)
{
    return synclink_crc16_update(0xFFFFu, data, len);
}
