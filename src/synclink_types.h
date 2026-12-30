#ifndef SYNCLINK_TYPES_H
#define SYNCLINK_TYPES_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define SYNCLINK_VERSION_MAJOR 4
#define SYNCLINK_PROTOCOL_VERSION 2
#define SYNCLINK_COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

/* 线格式标记按单字节在模块之间传递，结构布局不受编译器枚举宽度影响。 */
typedef uint8_t synclink_frame_type_t;
typedef uint8_t synclink_dtype_t;

/* 高半字节为协议版本。 */
enum {
    SYNCLINK_FRAME_DATA = (SYNCLINK_PROTOCOL_VERSION << 4) | 1,
    SYNCLINK_FRAME_CMD  = (SYNCLINK_PROTOCOL_VERSION << 4) | 2,
    SYNCLINK_FRAME_ACK  = (SYNCLINK_PROTOCOL_VERSION << 4) | 3
};

enum {
    SYNCLINK_U8 = 1, SYNCLINK_I8, SYNCLINK_U16, SYNCLINK_I16,
    SYNCLINK_U32, SYNCLINK_I32, SYNCLINK_U64, SYNCLINK_I64,
    SYNCLINK_F32, SYNCLINK_F64, SYNCLINK_BOOL, SYNCLINK_STRING, SYNCLINK_BYTES
};

/* 类型化的本地赋值和命令使用本机字节序。STRING/BYTES 借用 data，len 不含 NUL，接收端不可依赖 NUL。 */
typedef struct {
    uint8_t id;
    synclink_dtype_t type;
    union {
        uint8_t u8;
        int8_t i8;
        uint16_t u16;
        int16_t i16;
        uint32_t u32;
        int32_t i32;
        uint64_t u64;
        int64_t i64;
        float f32;
        double f64;
        uint8_t boolean;
        struct { const void *data; size_t len; } bytes;
    } value;
} synclink_value_t;

/* ACK 线上状态为 0..6，对应以下返回码的相反数。 */
typedef enum {
    SYNCLINK_OK             = 0,
    SYNCLINK_ERR_NOT_FOUND  = -1,
    SYNCLINK_ERR_TYPE       = -2,
    SYNCLINK_ERR_ACCESS     = -3,
    SYNCLINK_ERR_REJECTED   = -4,
    SYNCLINK_ERR_STALE      = -5,
    SYNCLINK_ERR_RANGE      = -6,
    SYNCLINK_ERR_ARGUMENT   = -7,
    SYNCLINK_ERR_DUP_ID     = -8,
    SYNCLINK_ERR_OVERFLOW   = -9,
    SYNCLINK_ERR_TX         = -10,
    SYNCLINK_ERR_FULL       = -11,
    SYNCLINK_ERR_TIMEOUT    = -12,
    SYNCLINK_ERR_FRAME      = -13,
    SYNCLINK_ERR_CRC        = -14,
    SYNCLINK_ERR_CLOCK      = -15,
    SYNCLINK_ERR_DISABLED   = -16,
    SYNCLINK_ERR_BUSY       = -17,
    SYNCLINK_ERR_DUP_LINK   = -18,
    SYNCLINK_ERR_CONFLICT   = -19
} synclink_status_t;

#endif
