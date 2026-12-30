/* 可选的共享字段定义。两端包含同一份头文件，各自绑定变量、选择权限。
 * SL_FIELD(LEVEL, 7, U16) 定义 ID LEVEL、类型 LEVEL_t 和值构造器 LEVEL_value。
 * 不生成全局变量、字符串表或运行时注册代码。 */
#ifndef SYNCLINK_SCHEMA_H
#define SYNCLINK_SCHEMA_H

#include "synclink.h"

/* 在源文件中声明只用来接收的字段时，值构造器可能完全不用。 */
#if defined(__GNUC__) || defined(__clang__)
#define SL_PRIVATE_INLINE static inline __attribute__((unused))
#else
#define SL_PRIVATE_INLINE static inline
#endif

#define SL_PRIVATE_KEY(key, id, tag)                                                          \
    enum { key = (id), key##_type = SYNCLINK_##tag };                                         \
    typedef char key##_check_id[((uintmax_t)(id) <= 255u) ? 1 : -1]

#define SL_PRIVATE_SCALAR(key, id, tag, ctype, make)                                          \
    SL_PRIVATE_KEY(key, id, tag);                                                             \
    SL_PRIVATE_INLINE synclink_value_t key##_value(ctype v) { return make(key, v); }          \
    typedef ctype key##_t

#define SL_PRIVATE_U8(k, i)   SL_PRIVATE_SCALAR(k, i, U8,   uint8_t,  synclink_u8)
#define SL_PRIVATE_I8(k, i)   SL_PRIVATE_SCALAR(k, i, I8,   int8_t,   synclink_i8)
#define SL_PRIVATE_U16(k, i)  SL_PRIVATE_SCALAR(k, i, U16,  uint16_t, synclink_u16)
#define SL_PRIVATE_I16(k, i)  SL_PRIVATE_SCALAR(k, i, I16,  int16_t,  synclink_i16)
#define SL_PRIVATE_U32(k, i)  SL_PRIVATE_SCALAR(k, i, U32,  uint32_t, synclink_u32)
#define SL_PRIVATE_I32(k, i)  SL_PRIVATE_SCALAR(k, i, I32,  int32_t,  synclink_i32)
#define SL_PRIVATE_U64(k, i)  SL_PRIVATE_SCALAR(k, i, U64,  uint64_t, synclink_u64)
#define SL_PRIVATE_I64(k, i)  SL_PRIVATE_SCALAR(k, i, I64,  int64_t,  synclink_i64)
#define SL_PRIVATE_F32(k, i)  SL_PRIVATE_SCALAR(k, i, F32,  float,    synclink_f32)
#define SL_PRIVATE_F64(k, i)  SL_PRIVATE_SCALAR(k, i, F64,  double,   synclink_f64)
#define SL_PRIVATE_BOOL(k, i) SL_PRIVATE_SCALAR(k, i, BOOL, bool,     synclink_bool)

#define SL_FIELD(key, id, tag) SL_PRIVATE_##tag(key, id)

/* 字符串容量包含结尾 NUL。字节数组长度固定，构造值时显式传入实际长度。 */
#define SL_STRING(key, id, capacity)                                                          \
    SL_PRIVATE_KEY(key, id, STRING);                                                          \
    SL_PRIVATE_INLINE synclink_value_t key##_value(const char *v) { return synclink_string(key, v); }\
    typedef char key##_t[(capacity) >= 1 && (capacity) <= 256 ? (long)(capacity) : -1L]

#define SL_BYTES(key, id, length)                                                             \
    SL_PRIVATE_KEY(key, id, BYTES);                                                           \
    SL_PRIVATE_INLINE synclink_value_t key##_value(const void *v, size_t n)                   \
    { return synclink_bytes(key, v, n); }                                                     \
    typedef uint8_t key##_t[(length) >= 1 && (length) <= 255 ? (long)(length) : -1L]

/* 检查指针类型和数组长度，防止同宽的不同类型被混用。 */
#if defined(__cplusplus)
#define SL_PRIVATE_ADDRESS(key, var) (&static_cast<key##_t &>(var))
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define SL_PRIVATE_ADDRESS(key, var) _Generic(&(var), key##_t *: &(var))
#else
/* C99 的指针相减要求目标类型兼容。sizeof 中的表达式不求值。 */
#define SL_PRIVATE_ADDRESS(key, var) (&(var) + 0 * sizeof(&(var) - (key##_t *)0))
#endif

#define SL_BIND(key, var, access)                                                             \
    { SL_PRIVATE_ADDRESS(key, var), sizeof(var) +                                             \
      0u * sizeof(char[sizeof(var) == sizeof(key##_t) ? 1 : -1]), (key), key##_type, (access) }

#define SL_VALUE(key, ...) key##_value(__VA_ARGS__)
#define synclink_send(sl, key, ...) synclink_send_value((sl), SL_VALUE(key, __VA_ARGS__))
/* 需要 synclink_batch.h。 */
#define synclink_queue(batch, key, ...) synclink_queue_value((batch), SL_VALUE(key, __VA_ARGS__))
#if SYNCLINK_ENABLE_MANAGER
/* 需要 synclink_manager.h，只有调用时才会引用管理层。 */
#define synclink_set(manager, key, ...) synclink_set_value((manager), SL_VALUE(key, __VA_ARGS__))
#endif

#endif
