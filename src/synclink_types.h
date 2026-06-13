/**
 * synclink_types.h - 公共类型、枚举与协议常量
 *
 * 协议帧格式（小端）:
 *   | 0xAA | 0x55 | TYPE(1) | SEQ(1) | LEN(2) | PAYLOAD(LEN) | CRC16(2) |
 *   CRC16 覆盖 TYPE..PAYLOAD（不含帧头）。
 *
 * DATA/CMD 的 payload 由若干 TLV 字段组成:
 *   | FIELD_ID(1) | DTYPE(1) | VLEN(1) | VALUE(VLEN) |
 * ACK 的 payload:
 *   | REQ_SEQ(1) | STATUS(1) |
 */
#ifndef SYNCLINK_TYPES_H
#define SYNCLINK_TYPES_H

#include <stdint.h>
#include <stddef.h>

/* 帧头两字节 */
#define SYNCLINK_SOF0 0xAAu
#define SYNCLINK_SOF1 0x55u

/* 帧固定开销：SOF(2)+TYPE(1)+SEQ(1)+LEN(2)+CRC(2) = 8 字节 */
#define SYNCLINK_FRAME_OVERHEAD 8u

/* TLV 字段头开销：FIELD_ID(1)+DTYPE(1)+VLEN(1) = 3 字节 */
#define SYNCLINK_TLV_HEADER 3u

/* 帧类型 */
typedef enum {
    SYNCLINK_FRAME_DATA = 0x01, /* GD32→ESP32 数据同步 */
    SYNCLINK_FRAME_CMD  = 0x02, /* ESP32→GD32 控制/设置命令 */
    SYNCLINK_FRAME_ACK  = 0x03  /* 命令应答 */
} synclink_frame_type_t;

/* 字段数据类型（DTYPE）。定长类型 VLEN 固定，STRING 变长 */
typedef enum {
    SYNCLINK_DT_U8     = 0x01,
    SYNCLINK_DT_I8     = 0x02,
    SYNCLINK_DT_U16    = 0x03,
    SYNCLINK_DT_I16    = 0x04,
    SYNCLINK_DT_U32    = 0x05,
    SYNCLINK_DT_I32    = 0x06,
    SYNCLINK_DT_U64    = 0x07,
    SYNCLINK_DT_I64    = 0x08,
    SYNCLINK_DT_F32    = 0x09,
    SYNCLINK_DT_F64    = 0x0A,
    SYNCLINK_DT_BOOL   = 0x0B,
    SYNCLINK_DT_STRING = 0x0C
} synclink_dtype_t;

/* API 返回码 */
typedef enum {
    SYNCLINK_OK              = 0,
    SYNCLINK_ERR_NULL        = -1,  /* 空指针参数 */
    SYNCLINK_ERR_FULL        = -2,  /* 表已满（字段表/pending 表） */
    SYNCLINK_ERR_NOT_FOUND   = -3,  /* 字段未登记 */
    SYNCLINK_ERR_TYPE        = -4,  /* 类型不匹配 */
    SYNCLINK_ERR_RANGE       = -5,  /* 长度/取值越界 */
    SYNCLINK_ERR_OVERFLOW    = -6,  /* 缓冲区不足 */
    SYNCLINK_ERR_DUP_ID      = -7,  /* 字段 ID 重复登记 */
    SYNCLINK_ERR_TX          = -8   /* 传输层写失败 */
} synclink_status_t;

/* ACK 状态码（随 ACK 帧回传，告知命令处理结果） */
typedef enum {
    SYNCLINK_ACK_OK            = 0x00, /* 命令已接受并应用 */
    SYNCLINK_ACK_UNKNOWN_FIELD = 0x01, /* 目标字段未登记 */
    SYNCLINK_ACK_TYPE_MISMATCH = 0x02, /* 数据类型与登记不符 */
    SYNCLINK_ACK_REJECTED      = 0x03  /* 应用层回调拒绝 */
} synclink_ack_status_t;

#endif /* SYNCLINK_TYPES_H */
