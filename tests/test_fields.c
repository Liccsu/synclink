#include "fixture.h"
#include "synclink_schema.h"
#include "synclink_batch.h"

SL_FIELD(COUNTER, 0, U32);
SL_FIELD(RATIO, 1, F32);
SL_FIELD(ENABLED, 2, BOOL);
SL_STRING(TITLE, 7, 16);
SL_BYTES(BLOCK, 255, 4);

typedef struct {
    COUNTER_t counter;
    RATIO_t ratio;
    ENABLED_t enabled;
    TITLE_t title;
    BLOCK_t block;
} values_t;

#define BIND(v, mode) {                      \
    SL_BIND(COUNTER, (v).counter, mode),      \
    SL_BIND(RATIO, (v).ratio, mode),          \
    SL_BIND(ENABLED, (v).enabled, mode),      \
    SL_BIND(TITLE, (v).title, mode),          \
    SL_BIND(BLOCK, (v).block, mode)           \
}

static void test_schema(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_PUBLISHER(tx, 64);
    SYNCLINK_DEFINE_SUBSCRIBER(rx, 64);
    values_t src = {0}, dst = {0};
    const synclink_field_t out[] = BIND(src, SYNCLINK_PUBLISH);
    const synclink_field_t in[] = BIND(dst, SYNCLINK_SUBSCRIBE);
    port_t port = {0};
    const uint8_t blob[] = {1, 0, 255, 0};
    CHECK_EQ_INT(ctx, synclink_open(&tx, out, capture_write, &port), 0);
    CHECK_EQ_INT(ctx, synclink_listen(&rx, in), 0);
    CHECK_EQ_INT(ctx, synclink_feed(&tx, blob, 1), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_feed(&tx, blob + 1, 1), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_feed(&tx, blob, sizeof(blob)), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_send(&tx, COUNTER, UINT32_C(0x12345678)), 0);
    CHECK(ctx, src.counter == UINT32_C(0x12345678) && port.writes == 1);
    CHECK_EQ_INT(ctx, deliver(&rx, &port.sent), 0);
    CHECK_EQ_INT(ctx, dst.counter, src.counter);
    CHECK_EQ_INT(ctx, synclink_send(&tx, TITLE, ""), 0);
    CHECK_EQ_INT(ctx, deliver(&rx, &port.sent), 0);
    CHECK_EQ_INT(ctx, dst.title[0], 0);
    CHECK_EQ_INT(ctx, synclink_send(&tx, TITLE, "123456789abcdef"), 0);
    CHECK_EQ_INT(ctx, synclink_send(&tx, TITLE, src.title + 5), 0);
    CHECK(ctx, !strcmp(src.title, "6789abcdef"));
    CHECK_EQ_INT(ctx, synclink_send(&tx, BLOCK, blob, sizeof(blob)), 0);
    CHECK_EQ_INT(ctx, synclink_send(&tx, RATIO, -1.25f), 0);
    CHECK_EQ_INT(ctx, synclink_send(&tx, ENABLED, true), 0);
    CHECK_EQ_INT(ctx, synclink_send_all(&tx), 0);
    CHECK_EQ_INT(ctx, deliver(&rx, &port.sent), 0);
    CHECK(ctx, dst.ratio == -1.25f && dst.enabled && !strcmp(dst.title, src.title));
    CHECK(ctx, !memcmp(dst.block, blob, sizeof(blob)));
    unsigned writes = port.writes;
    CHECK_EQ_INT(ctx, synclink_send(&tx, TITLE, "123456789abcdef0"), SYNCLINK_ERR_RANGE);
    CHECK_EQ_INT(ctx, synclink_send(&tx, TITLE, NULL), SYNCLINK_ERR_ARGUMENT);
    synclink_value_t invalid = synclink_bool(ENABLED, false);
    invalid.value.boolean = 2;
    CHECK_EQ_INT(ctx, synclink_send_value(&tx, invalid), SYNCLINK_ERR_RANGE);
    CHECK(ctx, src.enabled);
    invalid = synclink_string(TITLE, "ab");
    invalid.value.bytes.len = 3;
    CHECK_EQ_INT(ctx, synclink_send_value(&tx, invalid), SYNCLINK_ERR_RANGE);
    CHECK_EQ_INT(ctx, synclink_send(&tx, BLOCK, blob, 3), SYNCLINK_ERR_TYPE);
    CHECK_EQ_INT(ctx, synclink_send(&tx, BLOCK, blob, SIZE_MAX), SYNCLINK_ERR_RANGE);
    CHECK_EQ_INT(ctx, synclink_send_value(&tx, synclink_i32(COUNTER, -1)), SYNCLINK_ERR_TYPE);
    CHECK_EQ_INT(ctx, synclink_send_value(&tx, synclink_u8(3, 2)), SYNCLINK_ERR_NOT_FOUND);
    CHECK_EQ_INT(ctx, synclink_send(&rx, COUNTER, 9), SYNCLINK_ERR_ACCESS);
    CHECK_EQ_INT(ctx, synclink_send(NULL, ENABLED, true), SYNCLINK_ERR_ARGUMENT);
    CHECK(ctx, !strcmp(src.title, "6789abcdef") && port.writes == writes && src.counter == dst.counter);
    /* 单链路显式发送允许重试相同值。 */
    port.short_write = true;
    CHECK_EQ_INT(ctx, synclink_send(&tx, COUNTER, 9), SYNCLINK_ERR_TX);
    port.short_write = false;
    CHECK_EQ_INT(ctx, synclink_send(&tx, COUNTER, 9), 0);
    CHECK(ctx, src.counter == 9 && port.writes == writes + 2);
    CHECK_EQ_INT(ctx, deliver(&rx, &port.sent), 0);
    CHECK_EQ_INT(ctx, dst.counter, 9);
}

typedef struct {
    port_t port;
    synclink_batch_t *batch;
    int nested, requeued;
} writer_t;

static size_t write_changed(void *user, const uint8_t *data, size_t len)
{
    writer_t *w = user;
    size_t n = capture_write(&w->port, data, len);
    if (w->port.writes == 1) {
        w->requeued = synclink_queue(w->batch, COUNTER, 100);
        w->nested = synclink_flush(w->batch);
    }
    return n;
}

static void test_batch(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_DATA(sender, 9, 6);
    SYNCLINK_DEFINE_SUBSCRIBER(receiver, 9);
    synclink_batch_t batch = SYNCLINK_BATCH(&sender);
    writer_t w = {.batch = &batch};
    values_t src = {0}, dst = {0};
    const synclink_field_t out[] = {
        SL_BIND(COUNTER, src.counter, SYNCLINK_PUBLISH),
        SL_BIND(ENABLED, src.enabled, SYNCLINK_PUBLISH),
        SL_BIND(TITLE, src.title, SYNCLINK_PUBLISH),
        SL_BIND(RATIO, src.ratio, SYNCLINK_SUBSCRIBE)
    };
    const synclink_field_t in[] = BIND(dst, SYNCLINK_SUBSCRIBE);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, COUNTER, 1), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_flush(NULL), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_listen(&receiver, in), 0);
    CHECK_EQ_INT(ctx, synclink_open(&sender, out, write_changed, &w), 0);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, COUNTER, 0), 0);
    CHECK_EQ_INT(ctx, synclink_queue_field(&batch, 99), SYNCLINK_ERR_NOT_FOUND);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, RATIO, 3.0f), SYNCLINK_ERR_ACCESS);
    CHECK_EQ_INT(ctx, synclink_queue_value(&batch, synclink_i32(COUNTER, 1)), SYNCLINK_ERR_TYPE);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, TITLE, "12345678"), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK(ctx, !w.port.writes && !src.counter && !src.title[0]);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, COUNTER, 1), 0);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, COUNTER, 2), 0);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, ENABLED, true), 0);
    CHECK(ctx, src.counter == 2 && !w.port.writes);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK(ctx, w.port.writes == 1 && src.counter == 100);
    CHECK(ctx, !w.requeued && w.nested == SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, deliver(&receiver, &w.port.sent), 0);
    CHECK(ctx, dst.counter == 2 && dst.enabled);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK_EQ_INT(ctx, deliver(&receiver, &w.port.sent), 0);
    CHECK(ctx, dst.counter == 100 && w.port.writes == 2);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK_EQ_INT(ctx, w.port.writes, 2);
    /* 两个字段需要分帧。首帧短写后保留两项，重试时读取最新值。 */
    src.counter = 101;
    CHECK_EQ_INT(ctx, synclink_queue_field(&batch, COUNTER), 0);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, TITLE, "abc"), 0);
    w.port.short_write = true;
    CHECK_EQ_INT(ctx, synclink_flush(&batch), SYNCLINK_ERR_TX);
    CHECK_EQ_INT(ctx, w.port.writes, 3);
    w.port.short_write = false;
    CHECK_EQ_INT(ctx, synclink_queue(&batch, TITLE, "abcd"), 0);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK_EQ_INT(ctx, w.port.writes, 5);
    CHECK_EQ_INT(ctx, deliver(&receiver, &w.port.sent), 0);
    CHECK(ctx, !strcmp(dst.title, "abcd"));
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK_EQ_INT(ctx, w.port.writes, 5);
    /* 有效长度为零的空串也能触发变化。 */
    CHECK_EQ_INT(ctx, synclink_queue(&batch, TITLE, ""), 0);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK_EQ_INT(ctx, w.port.writes, 6);
    CHECK_EQ_INT(ctx, deliver(&receiver, &w.port.sent), 0);
    CHECK_EQ_INT(ctx, dst.title[0], 0);
    CHECK_EQ_INT(ctx, synclink_queue(&batch, TITLE, ""), 0);
    CHECK_EQ_INT(ctx, synclink_flush(&batch), 0);
    CHECK_EQ_INT(ctx, w.port.writes, 6);
}

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
static void test_inference(test_ctx_t *ctx)
{
    static uint8_t u8;
    static int8_t i8;
    static uint16_t u16;
    static int16_t i16;
    static uint32_t u32;
    static int32_t i32;
    static uint64_t u64;
    static int64_t i64;
    static float f32;
    static double f64;
    static bool flag;
    static char name[9] = "abc";
    static uint8_t bytes[8];
    static const synclink_field_t fields[] = {
        SL_PUBLISH(1, u8), SL_SUBSCRIBE(2, i8), SL_WRITABLE(3, u16),
        SL_AUTO(4, i16, SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE),
        SL_PUBLISH(5, u32), SL_PUBLISH(6, i32), SL_PUBLISH(7, u64), SL_PUBLISH(8, i64),
        SL_PUBLISH(9, f32), SL_PUBLISH(10, f64), SL_PUBLISH(11, flag),
        SL_PUBLISH(12, name), SL_PUBLISH(13, bytes)
    };
    for (size_t i = 0; i < SYNCLINK_COUNT_OF(fields); ++i) {
        CHECK_EQ_INT(ctx, fields[i].type, i + 1);
    }
    CHECK(ctx, fields[11].size == 9 && fields[12].size == 8);
    SYNCLINK_DEFINE(link);
    port_t port = {0};
    CHECK_EQ_INT(ctx, synclink_open(&link, fields, capture_write, &port), 0);
    CHECK_EQ_INT(ctx, synclink_send_all(&link), 0);
    CHECK_EQ_INT(ctx, synclink_send_field(&link, 2), SYNCLINK_ERR_ACCESS);
}
#endif

int main(void)
{
    test_ctx_t ctx = {0};
    RUN_TEST(&ctx, test_schema);
    RUN_TEST(&ctx, test_batch);
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    RUN_TEST(&ctx, test_inference);
#elif defined(REQUIRE_INFERENCE)
#error "C11 field inference not available"
#endif
    return ctx.failures != 0;
}
