/**
 * synclink_transport.h - 传输抽象层
 *
 * 把平台相关的串口收发隔离在此。集成时只需:
 *   1. 实现 write 回调：把 len 字节通过 UART 发出（阻塞或入队均可）。
 *   2. 实现 now_ms 回调：返回单调递增的毫秒计数（用于命令重传超时）。
 *   3. 在 UART 接收中断/轮询里调用 synclink_feed() 把收到的字节喂入。
 *
 * 解析器采用被动喂入模型，不主动读硬件，因此对中断/DMA/轮询都友好。
 */
#ifndef SYNCLINK_TRANSPORT_H
#define SYNCLINK_TRANSPORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * 发送回调：把 data[0..len-1] 通过串口发出。
 * @param ctx  用户上下文（透传 transport.ctx）
 * @return 实际写出的字节数；< len 视为发送失败。
 */
typedef uint16_t (*synclink_write_fn)(void *ctx, const uint8_t *data, uint16_t len);

/**
 * 毫秒时钟回调：返回单调递增的毫秒数（溢出回绕可接受，超时用无符号差值判断）。
 * @param ctx  用户上下文（透传 transport.ctx）
 */
typedef uint32_t (*synclink_now_ms_fn)(void *ctx);

/* 传输接口：函数指针 + 用户上下文，注入到 synclink 实例 */
typedef struct {
    synclink_write_fn  write;
    synclink_now_ms_fn now_ms;
    void              *ctx;
} synclink_transport_t;

#ifdef __cplusplus
}
#endif

#endif /* SYNCLINK_TRANSPORT_H */
