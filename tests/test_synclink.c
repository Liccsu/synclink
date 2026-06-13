/**
 * test_synclink.c - 同步层端到端测试
 *
 * 用内存管道把两个 synclink 实例互连：A.write 入 link_a2b，B.write 入 link_b2a。
 * pump() 把管道里的字节喂给对端 feed。可按概率丢帧来测试重传。
 */
#include "test_framework.h"
#include "synclink.h"
#include <string.h>

/* ---- 内存管道：单向字节队列，按帧边界记录以便整帧丢弃 ---- */
#define PIPE_CAP 2048
typedef struct {
    uint8_t  buf[PIPE_CAP];
    uint16_t head;
    uint16_t tail;
    int      drop_next; /* >0 时丢弃接下来这么多次 write（整帧） */
} pipe_t;

static void pipe_reset(pipe_t *p) { p->head = 0; p->tail = 0; p->drop_next = 0; }

static uint16_t pipe_write(pipe_t *p, const uint8_t *data, uint16_t len)
{
    uint16_t i;
    if (p->drop_next > 0) {
        p->drop_next--;
        return len; /* 假装发送成功，实则丢弃整帧（模拟链路丢包） */
    }
    for (i = 0; i < len; i++) {
        p->buf[p->tail++ % PIPE_CAP] = data[i];
    }
    return len;
}

/* ---- 全局时钟（测试可推进） ---- */
static uint32_t g_now_ms;

/* 两条管道 + 两端节点 */
static pipe_t g_a2b, g_b2a;

static uint16_t a_write(void *ctx, const uint8_t *d, uint16_t n) { (void)ctx; return pipe_write(&g_a2b, d, n); }
static uint16_t b_write(void *ctx, const uint8_t *d, uint16_t n) { (void)ctx; return pipe_write(&g_b2a, d, n); }
static uint32_t now_ms(void *ctx) { (void)ctx; return g_now_ms; }

/* 把管道中所有字节喂给目标实例 */
static void pump(pipe_t *p, synclink_t *dst)
{
    while (p->head != p->tail) {
        uint8_t b = p->buf[p->head++ % PIPE_CAP];
        synclink_feed(dst, &b, 1);
    }
}

/* ---- 测试 1: 各类型字段从 A 同步到 B 的镜像 ---- */

/* A 端（发送方）源数据 */
typedef struct {
    uint8_t  u8;
    int16_t  i16;
    uint32_t u32;
    int64_t  i64;
    float    f32;
    double   f64;
    uint8_t  flag;
    char     name[32];
} src_data_t;

/* B 端（接收方）镜像 */
typedef struct {
    uint8_t  u8;
    int16_t  i16;
    uint32_t u32;
    int64_t  i64;
    float    f32;
    double   f64;
    uint8_t  flag;
    char     name[32];
} mirror_data_t;

enum {
    F_U8 = 1, F_I16, F_U32, F_I64, F_F32, F_F64, F_FLAG, F_NAME
};

static void register_all(synclink_t *sl, void *base, int is_mirror)
{
    if (is_mirror) {
        mirror_data_t *m = (mirror_data_t *)base;
        synclink_register_field(sl, F_U8,   SYNCLINK_DT_U8,     &m->u8,  0);
        synclink_register_field(sl, F_I16,  SYNCLINK_DT_I16,    &m->i16, 0);
        synclink_register_field(sl, F_U32,  SYNCLINK_DT_U32,    &m->u32, 0);
        synclink_register_field(sl, F_I64,  SYNCLINK_DT_I64,    &m->i64, 0);
        synclink_register_field(sl, F_F32,  SYNCLINK_DT_F32,    &m->f32, 0);
        synclink_register_field(sl, F_F64,  SYNCLINK_DT_F64,    &m->f64, 0);
        synclink_register_field(sl, F_FLAG, SYNCLINK_DT_BOOL,   &m->flag,0);
        synclink_register_field(sl, F_NAME, SYNCLINK_DT_STRING, m->name, sizeof(m->name));
    } else {
        src_data_t *s = (src_data_t *)base;
        synclink_register_field(sl, F_U8,   SYNCLINK_DT_U8,     &s->u8,  0);
        synclink_register_field(sl, F_I16,  SYNCLINK_DT_I16,    &s->i16, 0);
        synclink_register_field(sl, F_U32,  SYNCLINK_DT_U32,    &s->u32, 0);
        synclink_register_field(sl, F_I64,  SYNCLINK_DT_I64,    &s->i64, 0);
        synclink_register_field(sl, F_F32,  SYNCLINK_DT_F32,    &s->f32, 0);
        synclink_register_field(sl, F_F64,  SYNCLINK_DT_F64,    &s->f64, 0);
        synclink_register_field(sl, F_FLAG, SYNCLINK_DT_BOOL,   &s->flag,0);
        synclink_register_field(sl, F_NAME, SYNCLINK_DT_STRING, s->name, sizeof(s->name));
    }
}

static void test_send_all_roundtrip(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta = { a_write, now_ms, NULL };
    synclink_transport_t tb = { b_write, now_ms, NULL };
    src_data_t src;
    mirror_data_t mir;

    pipe_reset(&g_a2b); pipe_reset(&g_b2a); g_now_ms = 0;
    memset(&src, 0, sizeof(src));
    memset(&mir, 0, sizeof(mir));

    synclink_init(&a, NULL, &ta);
    synclink_init(&b, NULL, &tb);
    register_all(&a, &src, 0);
    register_all(&b, &mir, 1);

    src.u8 = 200; src.i16 = -1234; src.u32 = 0xDEADBEEF;
    src.i64 = -1234567890123LL; src.f32 = 3.14159f; src.f64 = 2.718281828;
    src.flag = 1; strcpy(src.name, "centrifuge-01");

    CHECK_EQ_INT(ctx, synclink_send_all(&a), SYNCLINK_OK);
    pump(&g_a2b, &b);

    CHECK_EQ_INT(ctx, mir.u8, 200);
    CHECK_EQ_INT(ctx, mir.i16, -1234);
    CHECK(ctx, mir.u32 == 0xDEADBEEF);
    CHECK(ctx, mir.i64 == -1234567890123LL);
    CHECK(ctx, mir.f32 == 3.14159f);
    CHECK(ctx, mir.f64 == 2.718281828);
    CHECK_EQ_INT(ctx, mir.flag, 1);
    CHECK(ctx, strcmp(mir.name, "centrifuge-01") == 0);
}

static void test_send_single_field(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta = { a_write, now_ms, NULL };
    synclink_transport_t tb = { b_write, now_ms, NULL };
    src_data_t src;
    mirror_data_t mir;

    pipe_reset(&g_a2b); pipe_reset(&g_b2a); g_now_ms = 0;
    memset(&src, 0, sizeof(src));
    memset(&mir, 0, sizeof(mir));
    synclink_init(&a, NULL, &ta);
    synclink_init(&b, NULL, &tb);
    register_all(&a, &src, 0);
    register_all(&b, &mir, 1);

    src.u32 = 42;
    CHECK_EQ_INT(ctx, synclink_send_field(&a, F_U32), SYNCLINK_OK);
    pump(&g_a2b, &b);
    CHECK_EQ_INT(ctx, mir.u32, 42);
    CHECK_EQ_INT(ctx, mir.u8, 0); /* 其它字段未动 */
}

/* ---- 命令 ACK / 重传测试 ---- */

/* 接收端可被设置的字段 */
static uint32_t g_dev_speed;        /* 可写字段：转速设定值 */
static int      g_reject_next;      /* 置 1 时下次命令被回调拒绝 */

static synclink_ack_status_t b_on_command(synclink_t *sl, uint8_t id,
                                          synclink_dtype_t dtype,
                                          const uint8_t *value, uint8_t len)
{
    (void)sl; (void)id; (void)dtype; (void)value; (void)len;
    if (g_reject_next) {
        g_reject_next = 0;
        return SYNCLINK_ACK_REJECTED;
    }
    return SYNCLINK_ACK_OK;
}

/* 发送端 ACK 捕获 */
static int     g_ack_count;
static uint8_t g_ack_seq;
static uint8_t g_ack_status;
static int     g_fail_count;
static uint8_t g_fail_seq;

static void a_on_ack(synclink_t *sl, uint8_t seq, uint8_t status)
{
    (void)sl;
    g_ack_count++;
    g_ack_seq = seq;
    g_ack_status = status;
}

static void a_on_cmd_fail(synclink_t *sl, uint8_t seq)
{
    (void)sl;
    g_fail_count++;
    g_fail_seq = seq;
}

/* 建立 A=命令发起端, B=命令接收端 */
static void setup_cmd_pair(synclink_t *a, synclink_t *b,
                           synclink_transport_t *ta, synclink_transport_t *tb,
                           synclink_config_t *ca, synclink_config_t *cb)
{
    pipe_reset(&g_a2b); pipe_reset(&g_b2a); g_now_ms = 0;
    g_dev_speed = 0; g_reject_next = 0;
    g_ack_count = 0; g_ack_seq = 0; g_ack_status = 0xFF;
    g_fail_count = 0; g_fail_seq = 0;

    ta->write = a_write; ta->now_ms = now_ms; ta->ctx = NULL;
    tb->write = b_write; tb->now_ms = now_ms; tb->ctx = NULL;

    memset(ca, 0, sizeof(*ca));
    memset(cb, 0, sizeof(*cb));
    ca->on_ack = a_on_ack;
    ca->on_cmd_fail = a_on_cmd_fail;
    cb->on_command = b_on_command;

    synclink_init(a, ca, ta);
    synclink_init(b, cb, tb);
    synclink_register_field(b, F_U32, SYNCLINK_DT_U32, &g_dev_speed, 0);
}

static void test_command_ack_ok(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta, tb;
    synclink_config_t ca, cb;
    uint32_t val = 5000;
    int seq;

    setup_cmd_pair(&a, &b, &ta, &tb, &ca, &cb);

    seq = synclink_send_command(&a, F_U32, SYNCLINK_DT_U32, &val, sizeof(val));
    CHECK(ctx, seq > 0);
    CHECK_EQ_INT(ctx, synclink_pending_count(&a), 1);

    pump(&g_a2b, &b);              /* B 收到命令，应用并回 ACK */
    CHECK_EQ_INT(ctx, g_dev_speed, 5000);
    pump(&g_b2a, &a);              /* A 收到 ACK */
    CHECK_EQ_INT(ctx, g_ack_count, 1);
    CHECK_EQ_INT(ctx, g_ack_seq, seq);
    CHECK_EQ_INT(ctx, g_ack_status, SYNCLINK_ACK_OK);
    CHECK_EQ_INT(ctx, synclink_pending_count(&a), 0); /* 已确认，pending 清空 */
}

static void test_command_rejected(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta, tb;
    synclink_config_t ca, cb;
    uint32_t val = 9999;

    setup_cmd_pair(&a, &b, &ta, &tb, &ca, &cb);
    g_reject_next = 1;

    synclink_send_command(&a, F_U32, SYNCLINK_DT_U32, &val, sizeof(val));
    pump(&g_a2b, &b);
    CHECK_EQ_INT(ctx, g_dev_speed, 0); /* 被拒绝，不应写入 */
    pump(&g_b2a, &a);
    CHECK_EQ_INT(ctx, g_ack_status, SYNCLINK_ACK_REJECTED);
    CHECK_EQ_INT(ctx, synclink_pending_count(&a), 0);
}

static void test_command_unknown_field(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta, tb;
    synclink_config_t ca, cb;
    uint8_t val = 1;

    setup_cmd_pair(&a, &b, &ta, &tb, &ca, &cb);
    /* F_FLAG 未在 B 登记 */
    synclink_send_command(&a, F_FLAG, SYNCLINK_DT_BOOL, &val, sizeof(val));
    pump(&g_a2b, &b);
    pump(&g_b2a, &a);
    CHECK_EQ_INT(ctx, g_ack_status, SYNCLINK_ACK_UNKNOWN_FIELD);
}

static void test_command_retransmit_then_success(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta, tb;
    synclink_config_t ca, cb;
    uint32_t val = 1234;

    setup_cmd_pair(&a, &b, &ta, &tb, &ca, &cb);

    g_a2b.drop_next = 1; /* 丢掉首发命令帧 */
    synclink_send_command(&a, F_U32, SYNCLINK_DT_U32, &val, sizeof(val));
    pump(&g_a2b, &b);               /* 首帧被丢，B 没收到 */
    CHECK_EQ_INT(ctx, g_dev_speed, 0);
    CHECK_EQ_INT(ctx, synclink_pending_count(&a), 1);

    g_now_ms += SYNCLINK_CMD_ACK_TIMEOUT_MS + 1; /* 触发超时 */
    synclink_poll(&a);              /* 重传 */
    pump(&g_a2b, &b);               /* 这次 B 收到 */
    CHECK_EQ_INT(ctx, g_dev_speed, 1234);
    pump(&g_b2a, &a);               /* A 收到 ACK */
    CHECK_EQ_INT(ctx, g_ack_status, SYNCLINK_ACK_OK);
    CHECK_EQ_INT(ctx, synclink_pending_count(&a), 0);
}

static void test_command_retransmit_exhausted(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta, tb;
    synclink_config_t ca, cb;
    uint32_t val = 1;
    int seq, i;

    setup_cmd_pair(&a, &b, &ta, &tb, &ca, &cb);

    /* 丢掉首发 + 所有重传帧 */
    g_a2b.drop_next = 1 + SYNCLINK_CMD_MAX_RETRIES;
    seq = synclink_send_command(&a, F_U32, SYNCLINK_DT_U32, &val, sizeof(val));

    for (i = 0; i < SYNCLINK_CMD_MAX_RETRIES; i++) {
        g_now_ms += SYNCLINK_CMD_ACK_TIMEOUT_MS + 1;
        synclink_poll(&a); /* 每次重传仍被丢弃 */
    }
    /* 再过一个超时，重传次数已耗尽 -> 失败回调 */
    g_now_ms += SYNCLINK_CMD_ACK_TIMEOUT_MS + 1;
    synclink_poll(&a);
    CHECK_EQ_INT(ctx, g_fail_count, 1);
    CHECK_EQ_INT(ctx, g_fail_seq, seq);
    CHECK_EQ_INT(ctx, synclink_pending_count(&a), 0);
}

static void test_string_truncation(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta = { a_write, now_ms, NULL };
    synclink_transport_t tb = { b_write, now_ms, NULL };
    char src_name[64];
    char mir_name[8]; /* 故意比源短，触发截断 */

    pipe_reset(&g_a2b); pipe_reset(&g_b2a); g_now_ms = 0;
    memset(src_name, 0, sizeof(src_name));
    memset(mir_name, 0, sizeof(mir_name));
    strcpy(src_name, "abcdefghij"); /* 10 字符 */

    synclink_init(&a, NULL, &ta);
    synclink_init(&b, NULL, &tb);
    synclink_register_field(&a, F_NAME, SYNCLINK_DT_STRING, src_name, sizeof(src_name));
    synclink_register_field(&b, F_NAME, SYNCLINK_DT_STRING, mir_name, sizeof(mir_name));

    synclink_send_field(&a, F_NAME);
    pump(&g_a2b, &b);
    /* mir_name 容量 8，最多存 7 字符 + '\0' */
    CHECK_EQ_INT(ctx, (int)strlen(mir_name), 7);
    CHECK(ctx, strncmp(mir_name, "abcdefg", 7) == 0);
}

static void test_type_mismatch_on_command(test_ctx_t *ctx)
{
    synclink_t a, b;
    synclink_transport_t ta, tb;
    synclink_config_t ca, cb;
    uint16_t val = 7; /* 用 U16 发往 U32 字段 */

    setup_cmd_pair(&a, &b, &ta, &tb, &ca, &cb);
    synclink_send_command(&a, F_U32, SYNCLINK_DT_U16, &val, sizeof(val));
    pump(&g_a2b, &b);
    pump(&g_b2a, &a);
    CHECK_EQ_INT(ctx, g_ack_status, SYNCLINK_ACK_TYPE_MISMATCH);
    CHECK_EQ_INT(ctx, g_dev_speed, 0);
}

void run_synclink_tests(test_ctx_t *ctx);
void run_synclink_tests(test_ctx_t *ctx)
{
    RUN_TEST(ctx, test_send_all_roundtrip);
    RUN_TEST(ctx, test_send_single_field);
    RUN_TEST(ctx, test_command_ack_ok);
    RUN_TEST(ctx, test_command_rejected);
    RUN_TEST(ctx, test_command_unknown_field);
    RUN_TEST(ctx, test_command_retransmit_then_success);
    RUN_TEST(ctx, test_command_retransmit_exhausted);
    RUN_TEST(ctx, test_string_truncation);
    RUN_TEST(ctx, test_type_mismatch_on_command);
}

#ifdef SYNCLINK_TEST_STANDALONE
int main(void)
{
    test_ctx_t ctx;
    TEST_BEGIN(&ctx);
    run_synclink_tests(&ctx);
    printf("\nsynclink: %d checks, %d failures\n", ctx.checks, ctx.failures);
    return ctx.failures == 0 ? 0 : 1;
}
#endif
