#ifndef SYNCLINK_TRANSPORT_H
#define SYNCLINK_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 返回实际写入字节数。返回前必须消费或复制整帧，不可保留 data 指针。
 * 推荐一次整帧入队，空间不足时返回 0，避免发出半帧。 */
typedef size_t (*synclink_write_fn)(void *user, const uint8_t *data, size_t len);

/* 仅发起命令或使用管理层的定时功能时需要。单调毫秒计数，允许 uint32_t 自然回绕。 */
typedef uint32_t (*synclink_now_ms_fn)(void *user);

#ifdef __cplusplus
}
#endif
#endif
