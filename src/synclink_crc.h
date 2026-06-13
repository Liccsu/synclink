/**
 * synclink_crc.h - CRC-16/CCITT-FALSE 校验
 *
 * 参数: poly=0x1021, init=0xFFFF, refin=false, refout=false, xorout=0x0000。
 * 校验向量 "123456789" -> 0x29B1。
 */
#ifndef SYNCLINK_CRC_H
#define SYNCLINK_CRC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 一次性计算 data[0..len-1] 的 CRC16 */
uint16_t synclink_crc16(const uint8_t *data, uint16_t len);

/* 增量计算：以 crc 为初值继续累加 data[0..len-1]。首次调用传 0xFFFF */
uint16_t synclink_crc16_update(uint16_t crc, const uint8_t *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* SYNCLINK_CRC_H */
