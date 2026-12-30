/* SyncLink 4 — 无堆分配的双向字段同步和命令应答。最小示例见 examples/quickstart.c。 */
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
    synclink_dtype_t type;
    uint8_t access;
} synclink_field_t;

/* variable 传变量或数组本身，不能传指针。表和变量须在实例使用期间保持有效。 */
#define SYNCLINK_FIELD(id, type, variable, access)                                            \
    { &(variable), sizeof(variable), (id), (type), (access) }

/* C11 通过对象地址推导类型。只接受支持的标量、char 数组和 uint8_t 数组。
 * 不使用 default，指针、只读对象及不支持的类型在编译期报错。 */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__cplusplus)
/* MSVC 的 _Generic 要求数组长度完全匹配。它不支持变长数组，可直接用数组
 * 长度检查常量 ID，避免在 sizeof 内定义匿名结构体引发 C4116。 */
#if defined(_MSC_VER) && !defined(__clang__)
#define SL_PRIVATE_ARRAY_BOUND(var) sizeof(var)
#define SL_PRIVATE_ID(id) ((uint8_t)((id) + 0u * sizeof(char[(uintmax_t)(id) <= UINT8_MAX ? 1 : -1])))
#else
#define SL_PRIVATE_ARRAY_BOUND(var)
#define SL_PRIVATE_ID(id) ((uint8_t)((id) + 0u * sizeof(struct {                              \
    _Static_assert((uintmax_t)(id) <= UINT8_MAX, "SyncLink ID must be 0..255");               \
    char unused;                                                                              \
})))
#endif
#define SYNCLINK_TYPEOF(var) _Generic(&(var),                                                 \
    uint8_t *: SYNCLINK_U8,   int8_t *: SYNCLINK_I8,                                          \
    uint16_t *: SYNCLINK_U16, int16_t *: SYNCLINK_I16,                                        \
    uint32_t *: SYNCLINK_U32, int32_t *: SYNCLINK_I32,                                        \
    uint64_t *: SYNCLINK_U64, int64_t *: SYNCLINK_I64,                                        \
    float *: SYNCLINK_F32, double *: SYNCLINK_F64, bool *: SYNCLINK_BOOL,                     \
    char (*)[SL_PRIVATE_ARRAY_BOUND(var)]: SYNCLINK_STRING,                                    \
    uint8_t (*)[SL_PRIVATE_ARRAY_BOUND(var)]: SYNCLINK_BYTES)
#define SL_AUTO(id, var, access) SYNCLINK_FIELD(SL_PRIVATE_ID(id), SYNCLINK_TYPEOF(var), var, access)
#define SL_PUBLISH(id, var)   SL_AUTO(id, var, SYNCLINK_PUBLISH)
#define SL_SUBSCRIBE(id, var) SL_AUTO(id, var, SYNCLINK_SUBSCRIBE)
#define SL_WRITABLE(id, var)  SL_AUTO(id, var, SYNCLINK_WRITABLE)
#endif

/* 例如 synclink_send_command(&link, synclink_u32(ID_TARGET, 3000), NULL)。 */
#define SYNCLINK_SCALAR(name, member, tag, ctype)                                             \
    static inline synclink_value_t synclink_##name(uint8_t id, ctype v)                       \
    {                                                                                         \
        synclink_value_t cmd;                                                                 \
        cmd.id = id;                                                                          \
        cmd.type = tag;                                                                       \
        cmd.value.member = v;                                                                 \
        return cmd;                                                                           \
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

synclink_value_t synclink_string(uint8_t id, const char *value);
synclink_value_t synclink_bytes(uint8_t id, const void *data, size_t len);

/* C99 配置初始化简写。可选的权限表以字段 ID 作下标，只能收窄字段原有权限。
 * 一旦提供权限表，未列出的字段不开放。两个宏均接收数组本身。 */
#define SYNCLINK_FIELD_COUNT(table)                                                           \
    (SYNCLINK_COUNT_OF(table) + 0u * sizeof(char[sizeof(table) >= sizeof(synclink_field_t) ? 1 : -1]))
#define SYNCLINK_FIELDS(table) .fields = (table), .field_count = SYNCLINK_FIELD_COUNT(table)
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
    bool (*accept_command)(void *user, const synclink_value_t *cmd); /* 可选，写回前校验 */
    void (*on_result)(void *user, uint32_t request, uint8_t id, int status); /* ACK 或超时 */
    uint32_t first_request;       /* 初始请求号，0 默认从 1 开始 */
    uint32_t ack_timeout_ms;      /* 0 采用默认超时 */
    uint16_t max_attempts;        /* 含首次发送，1 表示不重传，0 采用默认次数 */
    uint8_t peer_window;          /* 对端去重窗口，0 默认等于本端窗口或构建默认值 */
    bool send_commands;           /* 预检发起命令所需的资源、write 和 now_ms */
} synclink_config_t;

/* 以下为实例的私有布局。已校验的表长最多为 256，运行时不保存初始化选项。 */
typedef struct {
    synclink_write_fn write;
    synclink_now_ms_fn now_ms;
    void *user;
    const synclink_field_t *fields;
    const uint8_t *access;
    void (*on_update)(void *user, uint8_t id);
    uint16_t field_count, access_count;
} synclink_binding_t;

#if SYNCLINK_ENABLE_MANAGER
typedef struct {
    synclink_frame_cb callback;
    void *user;
} synclink_route_t;
#endif

/* 用 SYNCLINK_DEFINE(name) 声明实例，按 &name 传递。不要复制或改写内部成员。 */
typedef struct {
    const synclink_storage_t *storage;
    struct {
        synclink_binding_t cfg;
#if SYNCLINK_ENABLE_MANAGER
        const synclink_route_t *route;
#endif
        synclink_decoder_state_t decoder;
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
    if (s->outbox) bytes += sizeof(*s->outbox);
    if (s->inbox) bytes += sizeof(*s->inbox);
    bytes += s->slots * (sizeof(synclink_pending_t) + SYNCLINK_SLOT_SIZE(s->value_size));
    return bytes + s->window * sizeof(synclink_record_t);
}

/* 初始化前也可调用 check。报告只写到调用方提供的结构中，实例不保存诊断信息。 */
#define SYNCLINK_NO_FIELD 256u
typedef uint8_t synclink_check_t;
enum {
    SYNCLINK_CHECK_OK, SYNCLINK_CHECK_CONFIG, SYNCLINK_CHECK_FIELD, SYNCLINK_CHECK_ACCESS,
    SYNCLINK_CHECK_WRITE, SYNCLINK_CHECK_CLOCK, SYNCLINK_CHECK_TX, SYNCLINK_CHECK_RX,
    SYNCLINK_CHECK_VALUE, SYNCLINK_CHECK_COMMAND_TX, SYNCLINK_CHECK_COMMAND_RX,
    SYNCLINK_CHECK_TIMEOUT, SYNCLINK_CHECK_ATTEMPTS, SYNCLINK_CHECK_WINDOW
};

typedef struct {
    synclink_check_t item;
    uint16_t field_id;           /* 出错字段。与字段无关时为 SYNCLINK_NO_FIELD */
    synclink_dtype_t type;                /* 字段表声明的类型 */
    uint32_t required, available; /* 错误处所需值、当前值，单位由 item 指定 */
    uint32_t tx_all;             /* 全部可发布字段按最大值合成一帧的正文长度 */
    uint16_t tx_single, rx_single; /* 最大单字段正文。接收侧也计入命令头和需要的 ACK */
    uint16_t tx_capacity, rx_capacity;
    uint16_t direct_write_id;    /* 首个同时开放 DATA 和 CMD 写入的字段，或 NO_FIELD */
} synclink_report_t;

#if SYNCLINK_ENABLE_DIAGNOSTICS
int synclink_check(const synclink_t *sl, const synclink_config_t *cfg, synclink_report_t *report);
const char *synclink_check_name(synclink_check_t item);
#endif

/* 初始化复制必要的配置，借用字段表和权限表。状态码为 SYNCLINK_OK 或负值。 */
int synclink_init(synclink_t *sl, const synclink_config_t *cfg);
const char *synclink_strerror(int status);

/* 常规接入只传实例、字段数组、写回调和用户上下文。纯接收端可省略后两项。 */
static inline int synclink_open_table(synclink_t *sl, const synclink_field_t *fields,
                                      size_t count, synclink_write_fn write, void *user)
{
#ifdef __cplusplus
    synclink_config_t cfg = {};
#else
    synclink_config_t cfg = {0};
#endif
    cfg.fields = fields;
    cfg.field_count = count;
    cfg.write = write;
    cfg.user = user;
    return synclink_init(sl, &cfg);
}

#define synclink_open(sl, fields, write, user)                                                \
    synclink_open_table((sl), (fields), SYNCLINK_FIELD_COUNT(fields), (write), (user))
#define synclink_listen(sl, fields) synclink_open((sl), (fields), NULL, NULL)

/* 只发送允许发布的字段。批量调用只发一帧，容量不足或字段无效时不调用 write。 */
int synclink_send_field(synclink_t *sl, uint8_t id);
int synclink_send_fields(synclink_t *sl, const uint8_t *ids, size_t count);
int synclink_send_all(synclink_t *sl);
/* 先校验，再更新本地发布变量并立即发送。短写后本地保留新值，重试同值仍会发送。 */
int synclink_send_value(synclink_t *sl, synclink_value_t value);
int synclink_heartbeat(synclink_t *sl);  /* 发布空 DATA */

/* 成功即首发已交给 write，最终结果由 on_result 通知。request 可传 NULL。 */
int synclink_send_command(synclink_t *sl, synclink_value_t cmd, uint32_t *request);
size_t synclink_pending_count(const synclink_t *sl);
int synclink_poll(synclink_t *sl);

/* 消费全部输入，返回本批第一处错误。reset_rx 只丢弃半帧，保留去重记录。 */
int synclink_feed(synclink_t *sl, const uint8_t *data, size_t len);
void synclink_reset_rx(synclink_t *sl);

#ifdef __cplusplus
}
#endif
#endif
