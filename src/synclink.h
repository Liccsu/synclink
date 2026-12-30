/* SyncLink 3 — 无堆分配的双向字段同步和命令应答。最小示例见 examples/quickstart.c。 */
#ifndef SYNCLINK_H
#define SYNCLINK_H

#include "synclink_storage.h"
#include "synclink_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 字段权限可按位组合。只有显式授权的帧才能改写本地值。 */
#define SYNCLINK_PUBLISH   0x01u  /* 可通过 DATA 发布 */
#define SYNCLINK_SUBSCRIBE 0x02u  /* 可接收 DATA */
#define SYNCLINK_WRITABLE  0x04u  /* 可接收 CMD */

typedef struct {
    void *ptr;
    size_t size;        /* 存储字节数，STRING 包含结尾 NUL */
    uint8_t id;
    uint8_t type;
    uint8_t access;
} synclink_field_t;

/* variable 传变量或数组本身，不能传指针。表和变量须在实例使用期间保持有效。 */
#define SYNCLINK_FIELD(id, type, variable, access) \
    { &(variable), sizeof(variable), (id), (type), (access) }

/* 命令使用本机字节序。STRING/BYTES 借用 data，len 不含 NUL，接收端不可依赖 NUL。 */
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
} synclink_command_t;

/* 例如 synclink_send_command(&link, synclink_u32(ID_TARGET, 3000), NULL)。 */
#define SYNCLINK_SCALAR(name, member, tag, ctype)                          \
    static inline synclink_command_t synclink_##name(uint8_t id, ctype v) \
    {                                                                     \
        synclink_command_t cmd;                                           \
        cmd.id = id;                                                      \
        cmd.type = tag;                                                   \
        cmd.value.member = v;                                             \
        return cmd;                                                       \
    }

SYNCLINK_SCALAR(u8, u8, SYNCLINK_U8, uint8_t)
SYNCLINK_SCALAR(i8, i8, SYNCLINK_I8, int8_t)
SYNCLINK_SCALAR(u16, u16, SYNCLINK_U16, uint16_t)
SYNCLINK_SCALAR(i16, i16, SYNCLINK_I16, int16_t)
SYNCLINK_SCALAR(u32, u32, SYNCLINK_U32, uint32_t)
SYNCLINK_SCALAR(i32, i32, SYNCLINK_I32, int32_t)
SYNCLINK_SCALAR(u64, u64, SYNCLINK_U64, uint64_t)
SYNCLINK_SCALAR(i64, i64, SYNCLINK_I64, int64_t)
SYNCLINK_SCALAR(f32, f32, SYNCLINK_F32, float)
SYNCLINK_SCALAR(f64, f64, SYNCLINK_F64, double)
SYNCLINK_SCALAR(bool, boolean, SYNCLINK_BOOL, bool)
#undef SYNCLINK_SCALAR

synclink_command_t synclink_string(uint8_t id, const char *value);
synclink_command_t synclink_bytes(uint8_t id, const void *data, size_t len);

/* C99 配置初始化简写。可选的权限表以字段 ID 作下标，只能收窄字段原有权限。
 * 一旦提供权限表，未列出的字段不开放。两个宏均接收数组本身。 */
#define SYNCLINK_FIELDS(table) .fields = (table), .field_count = SYNCLINK_COUNT_OF(table)
#define SYNCLINK_ACCESS(table) .access = (table), .access_count = SYNCLINK_COUNT_OF(table)

/* 所有回调共享 user，均同步执行。一个实例由单个任务驱动，不得重入 feed/poll。 */
typedef struct {
    synclink_write_fn write;      /* 发送或接收命令时必填 */
    synclink_now_ms_fn now_ms;    /* 发起命令或管理层启用计时功能时必填 */
    void *user;
    const synclink_field_t *fields;
    size_t field_count;
    const uint8_t *access;
    size_t access_count;
    void (*on_update)(void *user, uint8_t id);  /* 整帧写回后按字段表顺序通知 */
    bool (*accept_command)(void *user, const synclink_command_t *cmd); /* 可选，写回前校验 */
    void (*on_result)(void *user, uint32_t request, uint8_t id, int status); /* ACK 或超时 */
    uint32_t first_request;       /* 初始请求号，0 默认从 1 开始 */
    uint32_t ack_timeout_ms;      /* 0 采用默认超时 */
    uint16_t max_attempts;        /* 含首次发送，1 表示不重传，0 采用默认次数 */
    uint8_t peer_window;          /* 对端去重窗口，0 默认等于本端窗口或构建默认值 */
} synclink_config_t;

/* 用 SYNCLINK_DEFINE(name) 声明实例，按 &name 传递。不要复制或改写内部成员。 */
typedef struct {
    const synclink_storage_t *storage;
    struct {
        synclink_config_t cfg;
        synclink_decoder_state_t decoder;
        uint32_t next_request, newest;
        uint8_t pending_count, history_head;
        bool initialized : 1;
        bool polling : 1;
        bool sending : 1;
    } state;
} synclink_t;

/* 可在初始化前估算本实例的静态 RAM，包括句柄和各项缓冲。未计只读描述符、
 * 链接对齐、应用存储或管理层。sizeof(synclink_t) 仅是句柄大小。 */
static inline size_t synclink_ram_size(const synclink_t *sl)
{
    if (!sl || !sl->storage) {
        return 0;
    }
    const synclink_storage_t *s = sl->storage;
    size_t bytes = sizeof(*sl);
    if (s->tx_size) bytes += SYNCLINK_FRAME_SIZE(s->tx_size);
    if (s->rx_size) bytes += s->rx_capacity;
    bytes += s->slots * (sizeof(synclink_pending_t) + SYNCLINK_SLOT_SIZE(s->value_size));
    return bytes + s->window * sizeof(synclink_record_t);
}

/* 初始化复制配置，借用字段表和权限表。状态码为 SYNCLINK_OK 或负值。 */
int synclink_init(synclink_t *sl, const synclink_config_t *cfg);
const char *synclink_strerror(int status);

/* 只发送允许发布的字段。批量调用只发一帧，容量不足或字段无效时不调用 write。 */
int synclink_send_field(synclink_t *sl, uint8_t id);
int synclink_send_fields(synclink_t *sl, const uint8_t *ids, size_t count);
int synclink_send_all(synclink_t *sl);
int synclink_heartbeat(synclink_t *sl);  /* 发布空 DATA */

/* 成功即首发已交给 write，最终结果由 on_result 通知。request 可传 NULL。 */
int synclink_send_command(synclink_t *sl, synclink_command_t cmd, uint32_t *request);
size_t synclink_pending_count(const synclink_t *sl);
int synclink_poll(synclink_t *sl);

/* 消费全部输入，返回本批第一处错误。reset_rx 只丢弃半帧，保留去重记录。 */
int synclink_feed(synclink_t *sl, const uint8_t *data, size_t len);
void synclink_reset_rx(synclink_t *sl);

#ifdef __cplusplus
}
#endif
#endif
