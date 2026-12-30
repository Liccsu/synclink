#ifndef SYNCLINK_STORAGE_H
#define SYNCLINK_STORAGE_H

#include "synclink_codec.h"

/* 以下是声明宏使用的内部布局。每个实例独占实际缓冲，描述符可放入只读段。
 * 不把字节数组强转成结构体，避免对齐和有效类型问题。 */
typedef struct {
    uint32_t request, sent_ms;
    uint16_t len;
    uint8_t retries, id;
} synclink_pending_t;

typedef struct {
    uint16_t checksum;
    uint8_t id, status;
} synclink_record_t;

/* 只有实际启用了对应方向的实例才分配命令状态。 */
typedef struct {
    void (*on_result)(void *user, uint32_t request, uint8_t id, int status);
    uint32_t next_request, ack_timeout_ms;
    uint16_t max_attempts;
    uint8_t peer_window, pending_count;
} synclink_outbox_t;

typedef struct {
    bool (*accept_command)(void *user, const synclink_value_t *cmd);
    uint32_t newest;
    uint8_t history_head;
} synclink_inbox_t;

typedef struct {
    uint8_t *tx, *rx, *frames;
    synclink_pending_t *pending;
    synclink_record_t *history;
    synclink_outbox_t *outbox;
    synclink_inbox_t *inbox;
    uint16_t tx_size, rx_size, tx_offset, rx_capacity;
    uint8_t value_size, slots, window;
} synclink_storage_t;

#define SYNCLINK_CMD_BODY_SIZE_FOR(value) (4u + 3u + (value))
#define SYNCLINK_CMD_BODY_SIZE SYNCLINK_CMD_BODY_SIZE_FOR(SYNCLINK_MAX_VALUE_SIZE)
#define SYNCLINK_SLOT_SIZE(value) SYNCLINK_FRAME_SIZE(SYNCLINK_CMD_BODY_SIZE_FOR(value))

/* C99 不允许零长数组。关闭的资源不引用占位对象，链接时可以完全移除。
 * 负的数组长度令非法声明在编译阶段报错，防止容量截断。 */
#define SYNCLINK_PRIVATE_LEN(ok, n) ((ok) ? (long)((n) != 0 ? (n) : 1u) : -1L)
#ifdef __cplusplus
#define SYNCLINK_PRIVATE_BIND(storage_) { &(storage_), {} }
#else
#define SYNCLINK_PRIVATE_BIND(storage_) { .storage = &(storage_) }
#endif

#define SYNCLINK_PRIVATE_LINK(name, tx, rx, value, count, win, bytes, slots, records, out, in)\
    static uint8_t name##_sl_tx[SYNCLINK_PRIVATE_LEN((unsigned long)(tx) <= 65273UL,          \
                                    (tx) ? SYNCLINK_FRAME_SIZE(tx) : 0)];                     \
    static uint8_t name##_sl_rx[SYNCLINK_PRIVATE_LEN((unsigned long)(rx) <= 65273UL,          \
                                    (rx) ? SYNCLINK_FRAME_SIZE(rx) - 2u : 0)];                \
    static const synclink_storage_t name##_sl_storage = {                                     \
        (tx) ? name##_sl_tx : NULL, (rx) ? name##_sl_rx : NULL, bytes, slots, records, out, in,\
        (tx), (rx), SYNCLINK_BODY_OFFSET(tx), (rx) ? sizeof(name##_sl_rx) : 0,                \
        (value), (count), (win)                                                               \
    };                                                                                        \
    static synclink_t name = SYNCLINK_PRIVATE_BIND(name##_sl_storage)

/* 显式容量，单位为正文字节。count=0 禁用命令发送，win=0 禁用命令接收。
 * 所有参数须为整数常量。该声明已包含 static，可在文件或函数内使用。 */
#define SYNCLINK_DEFINE_CUSTOM(name, tx, rx, value, count, win)                               \
    static synclink_outbox_t name##_sl_outbox;                                                \
    static synclink_inbox_t name##_sl_inbox;                                                  \
    static synclink_pending_t name##_sl_pending[SYNCLINK_PRIVATE_LEN(                         \
        (unsigned long)(count) <= 255 &&                                                      \
        (!(count) || (SYNCLINK_ENABLE_CMD_TX && (rx) >= 5)), count)];                         \
    static synclink_record_t name##_sl_history[SYNCLINK_PRIVATE_LEN(                          \
        (unsigned long)(win) <= 255 &&                                                        \
        (!(win) || (SYNCLINK_ENABLE_CMD_RX && (rx) > 0)), win)];                              \
    static uint8_t name##_sl_frames[SYNCLINK_PRIVATE_LEN(                                     \
        (value) >= 8 && (value) <= 255, (unsigned long)(count) * SYNCLINK_SLOT_SIZE(value))]; \
    SYNCLINK_PRIVATE_LINK(name, tx, rx, value, count, win,                                    \
        (count) ? name##_sl_frames : NULL, (count) ? name##_sl_pending : NULL,                \
        (win) ? name##_sl_history : NULL, (count) ? &name##_sl_outbox : NULL,                 \
        (win) ? &name##_sl_inbox : NULL)

/* 常用声明。纯数据链路没有命令缓存，单值长度仅受线格式和帧容量限制。 */
#define SYNCLINK_DEFINE(name)                                                                 \
    SYNCLINK_DEFINE_SIZED(name, SYNCLINK_TX_PAYLOAD_SIZE, SYNCLINK_RX_PAYLOAD_SIZE)
#define SYNCLINK_DEFINE_SIZED(name, tx, rx)                                                   \
    SYNCLINK_DEFINE_CUSTOM(name, tx, rx, SYNCLINK_MAX_VALUE_SIZE, SYNCLINK_MAX_PENDING,       \
                           (SYNCLINK_ENABLE_CMD_RX ? SYNCLINK_CMD_WINDOW : 0))
#define SYNCLINK_DEFINE_DATA(name, tx, rx)                                                    \
    SYNCLINK_PRIVATE_LINK(name, tx, rx, 255, 0, 0, NULL, NULL, NULL, NULL, NULL)

/* 单向 DATA 不预留反向缓冲和命令状态。紧凑双向保留每个已启用的命令方向。 */
#define SYNCLINK_DEFINE_PUBLISHER(name, tx) SYNCLINK_DEFINE_DATA(name, tx, 0)
#define SYNCLINK_DEFINE_SUBSCRIBER(name, rx) SYNCLINK_DEFINE_DATA(name, 0, rx)
#define SYNCLINK_DEFINE_SMALL(name)                                                           \
    SYNCLINK_DEFINE_CUSTOM(name, 64, 64, 16, (SYNCLINK_MAX_PENDING ? 1 : 0),                  \
                           (SYNCLINK_ENABLE_CMD_RX ? 4 : 0))

/* 多处复用同一预算时，可在项目头文件中定义 prefix_TX 等五个具名常量。 */
#define SYNCLINK_DEFINE_PROFILE(name, prefix)                                                 \
    SYNCLINK_DEFINE_CUSTOM(name, prefix##_TX, prefix##_RX, prefix##_VALUE,                    \
                           prefix##_PENDING, prefix##_WINDOW)

#endif
