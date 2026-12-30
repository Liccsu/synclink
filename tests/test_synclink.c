#include "fixture.h"

static void test_config(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(sl);
    uint32_t value = 0;
    synclink_field_t fields[] = {
        SYNCLINK_FIELD(255, SYNCLINK_U32, value, SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(255, SYNCLINK_U32, value, SYNCLINK_SUBSCRIBE)
    };
    synclink_config_t cfg = { .fields = fields, .field_count = 2 };
    CHECK_EQ_INT(ctx, synclink_init(NULL, &cfg), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_init(&sl, NULL), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_DUP_ID);
    cfg.field_count = 1;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_OK);
    CHECK_EQ_INT(ctx, synclink_send_field(&sl, 255), SYNCLINK_ERR_ACCESS);
    CHECK_EQ_INT(ctx, synclink_feed(&sl, NULL, 0), SYNCLINK_OK);
    CHECK_EQ_INT(ctx, synclink_feed(&sl, NULL, 1), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_feed(NULL, NULL, 0), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_send_all(NULL), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_send_field(NULL, 0), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_send_fields(&sl, NULL, 1), SYNCLINK_ERR_ARGUMENT);
    fields[0].type = 255;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_TYPE);
    fields[0].type = SYNCLINK_U64;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_TYPE);
    fields[0].type = SYNCLINK_U32;
    fields[0].access = 0;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_ARGUMENT);
    fields[0].access = SYNCLINK_PUBLISH;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_ARGUMENT);
    cfg.write = capture_write;
    fields[0].ptr = NULL;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_ARGUMENT);
    fields[0].ptr = &value;
    fields[0].type = SYNCLINK_STRING;
    fields[0].size = 0;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_RANGE);
    fields[0].size = SYNCLINK_MAX_VALUE_SIZE + 2;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_RANGE);
    cfg.field_count = 257;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_ARGUMENT);
    for (int error = SYNCLINK_ERR_DUP_LINK; error <= SYNCLINK_OK; ++error) {
        CHECK(ctx, strcmp(synclink_strerror(error), synclink_strerror(1)) != 0);
    }
}

typedef struct {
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
    uint8_t flag;
    char name[24];
    uint8_t bytes[15];
} values_t;

#define TABLE(v, access) { \
    SYNCLINK_FIELD(0, SYNCLINK_U8, (v).u8, access), \
    SYNCLINK_FIELD(99, SYNCLINK_I8, (v).i8, access), \
    SYNCLINK_FIELD(14, SYNCLINK_U16, (v).u16, access), \
    SYNCLINK_FIELD(28, SYNCLINK_I16, (v).i16, access), \
    SYNCLINK_FIELD(1, SYNCLINK_U32, (v).u32, access), \
    SYNCLINK_FIELD(9, SYNCLINK_I32, (v).i32, access), \
    SYNCLINK_FIELD(7, SYNCLINK_U64, (v).u64, access), \
    SYNCLINK_FIELD(10, SYNCLINK_I64, (v).i64, access), \
    SYNCLINK_FIELD(2, SYNCLINK_F32, (v).f32, access), \
    SYNCLINK_FIELD(5, SYNCLINK_F64, (v).f64, access), \
    SYNCLINK_FIELD(6, SYNCLINK_BOOL, (v).flag, access), \
    SYNCLINK_FIELD(22, SYNCLINK_STRING, (v).name, access), \
    SYNCLINK_FIELD(255, SYNCLINK_BYTES, (v).bytes, access) \
}

static void test_fields(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(a);
    SYNCLINK_DEFINE(b);
    port_t port = {0};
    values_t v = {200, -123, 65535, -32768, 3000, INT32_MIN, UINT64_MAX, INT64_MIN,
                  23.5f, -0.125, 1, "hello from synclink", {0, 0xff, 0, 0x80}};
    values_t m = {0};
    const synclink_field_t tx[] = TABLE(v, SYNCLINK_PUBLISH);
    const synclink_field_t rx[] = TABLE(m, SYNCLINK_SUBSCRIBE);
    synclink_config_t cfg = {.write = capture_write, .user = &port, .fields = tx,
                             .field_count = SYNCLINK_COUNT_OF(tx)};
    CHECK_EQ_INT(ctx, synclink_init(&a, &cfg), 0);
    cfg.fields = rx;
    cfg.write = NULL;
    cfg.on_update = on_update;
    CHECK_EQ_INT(ctx, synclink_init(&b, &cfg), 0);
    const uint8_t ids[] = {1, 2};
    const uint8_t golden[] = {0,6,0x21,1,0x54,0xb8,0x0b,1,3,2,0x94,1,5,0xbc,0x41,0xcb,0x23,0};
    CHECK_EQ_INT(ctx, synclink_send_fields(&a, ids, 2), 0);
    CHECK_EQ_INT(ctx, port.sent.len, sizeof(golden));
    CHECK(ctx, !memcmp(port.sent.data, golden, sizeof(golden)));
    CHECK_EQ_INT(ctx, deliver(&b, &port.sent), 0);
    CHECK(ctx, m.u32 == v.u32 && m.f32 == v.f32 && m.u8 == 0);
    CHECK_EQ_INT(ctx, port.updates, 2);
    CHECK_EQ_INT(ctx, synclink_send_all(&a), 0);
    CHECK_EQ_INT(ctx, deliver(&b, &port.sent), 0);
    CHECK_EQ_INT(ctx, port.updates, 2 + SYNCLINK_COUNT_OF(tx));
    CHECK(ctx, m.u8 == v.u8 && m.i8 == v.i8 && m.u16 == v.u16 && m.i16 == v.i16);
    CHECK(ctx, m.u32 == v.u32 && m.i32 == v.i32 && m.u64 == v.u64 && m.i64 == v.i64);
    CHECK(ctx, m.f32 == v.f32 && m.f64 == v.f64 && m.flag == v.flag);
    CHECK(ctx, !strcmp(m.name, v.name) && !memcmp(m.bytes, v.bytes, sizeof(v.bytes)));
    v.name[0] = 0;
    CHECK_EQ_INT(ctx, synclink_send_field(&a, 22), 0);
    CHECK_EQ_INT(ctx, deliver(&b, &port.sent), 0);
    CHECK_EQ_INT(ctx, m.name[0], 0);

    const uint8_t duplicate[] = {1,1};
    CHECK_EQ_INT(ctx, synclink_send_fields(&a, duplicate, 2), SYNCLINK_ERR_DUP_ID);
    CHECK_EQ_INT(ctx, synclink_send_field(&a, 17), SYNCLINK_ERR_NOT_FOUND);
    memset(v.name, 'x', sizeof(v.name));
    CHECK_EQ_INT(ctx, synclink_send_all(&a), SYNCLINK_ERR_RANGE);
    v.flag = 2;
    CHECK_EQ_INT(ctx, synclink_send_field(&a, 6), SYNCLINK_ERR_RANGE);
    CHECK_EQ_INT(ctx, port.writes, 3);
    port.short_write = true;
    CHECK_EQ_INT(ctx, synclink_send_field(&a, 0), SYNCLINK_ERR_TX);
}

static void test_invalid_data(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(sl);
    port_t port = {0};
    uint8_t flag = 0, plain = 0;
    uint32_t value = 7;
    char name[3] = "ok";
    const synclink_field_t rx[] = {
        SYNCLINK_FIELD(1, SYNCLINK_BOOL, flag, SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(2, SYNCLINK_U32, value, SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(3, SYNCLINK_STRING, name, SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(4, SYNCLINK_U8, plain, SYNCLINK_PUBLISH)
    };
    synclink_config_t cfg = {.write = capture_write, .user = &port, .fields = rx,
                             .field_count = SYNCLINK_COUNT_OF(rx), .on_update = on_update};
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), 0);
    const struct { uint8_t len; int error; uint8_t body[12]; } cases[] = {
        {4, SYNCLINK_ERR_FRAME, {1, 0xb1, 1, 2}},
        {6, SYNCLINK_ERR_FRAME, {1, 0xb1, 1, 2, 0x54, 0}},
        {5, SYNCLINK_ERR_TYPE, {1, 0xb1, 1, 2, 0x50}},
        {6, SYNCLINK_ERR_TYPE, {1, 0xb1, 1, 2, 0x51, 9}},
        {8, SYNCLINK_ERR_RANGE, {1, 0xb1, 1, 3, 0xc3, 'a', 'b', 'c'}},
        {4, SYNCLINK_ERR_RANGE, {3, 0xc2, 'a', 0}},
        {3, SYNCLINK_ERR_RANGE, {1, 0xb1, 2}},
        {2, SYNCLINK_ERR_FRAME, {3, 0xcf}},
        {3, SYNCLINK_ERR_FRAME, {3, 0xcf, 255}},
        {4, SYNCLINK_ERR_FRAME, {3, 0xcf, 1, 'a'}},
        {6, SYNCLINK_ERR_DUP_ID, {1, 0xb1, 1, 1, 0xb1, 0}},
        {3, SYNCLINK_ERR_TYPE, {1, 0x11, 1}}
    };
    for (size_t i = 0; i < SYNCLINK_COUNT_OF(cases); ++i) {
        CHECK_EQ_INT(ctx, inject(&sl, SYNCLINK_FRAME_DATA, cases[i].body, cases[i].len),
                     cases[i].error);
        CHECK(ctx, !flag && value == 7 && !strcmp(name, "ok") && !port.updates);
    }
    const uint8_t extras[] = {99, 0xe1, 42, 4, 0x11, 99, 1, 0xb1, 1};
    CHECK_EQ_INT(ctx, inject(&sl, SYNCLINK_FRAME_DATA, extras, sizeof(extras)), 0);
    CHECK(ctx, flag && !plain && port.updates == 1);
    CHECK_EQ_INT(ctx, inject(&sl, SYNCLINK_FRAME_DATA, NULL, 0), 0);
    CHECK_EQ_INT(ctx, port.updates, 1);
}

static void test_capacity(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(sl);
    port_t port = {0};
    uint8_t values[256] = {0};
    synclink_field_t fields[256];
    for (size_t i = 0; i < 256; ++i) {
        fields[i] = (synclink_field_t)SYNCLINK_FIELD((uint8_t)i, SYNCLINK_U8, values[i],
                                                     SYNCLINK_PUBLISH);
    }
    synclink_config_t cfg = {.write = capture_write, .user = &port, .fields = fields,
                             .field_count = 256};
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_send_all(&sl), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, port.writes, 0);
    CHECK_EQ_INT(ctx, synclink_send_field(&sl, 255), 0);
    CHECK_EQ_INT(ctx, port.writes, 1);
}

typedef struct {
    synclink_t *link;
    uint8_t a, b;
    uint8_t order[2];
    unsigned calls;
    int feed_rc, poll_rc;
    bool consistent;
} observer_t;

static void observe(void *user, uint8_t id)
{
    observer_t *o = user;
    if (o->calls < 2) {
        o->order[o->calls] = id;
    }
    if (!o->calls) {
        o->consistent = o->a == 5 && o->b == 7;
        const uint8_t byte = 0;
        o->feed_rc = synclink_feed(o->link, &byte, 1);
        o->poll_rc = synclink_poll(o->link);
    }
    ++o->calls;
}

static void test_snapshot(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(observed);
    observer_t o = {.link = &observed};
    const synclink_field_t fields[] = {
        SYNCLINK_FIELD(2, SYNCLINK_U8, o.b, SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(1, SYNCLINK_U8, o.a, SYNCLINK_SUBSCRIBE)
    };
    synclink_config_t cfg = {.fields = fields, .field_count = 2, .user = &o, .on_update = observe};
    const uint8_t data[] = {1,0x11,5,2,0x11,7};
    CHECK_EQ_INT(ctx, synclink_init(o.link, &cfg), 0);
    CHECK_EQ_INT(ctx, inject(o.link, SYNCLINK_FRAME_DATA, data, sizeof(data)), 0);
    CHECK(ctx, o.consistent && o.calls == 2 && o.order[0] == 2 && o.order[1] == 1);
    CHECK_EQ_INT(ctx, o.feed_rc, SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, o.poll_rc, SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, synclink_send_all(o.link), SYNCLINK_ERR_ARGUMENT);
    const uint8_t cmd[] = {1,0,0,0,2,0x11,7};
    CHECK_EQ_INT(ctx, inject(o.link, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), SYNCLINK_ERR_ACCESS);
    CHECK_EQ_INT(ctx, inject(o.link, SYNCLINK_FRAME_DATA, data, sizeof(data)), 0);
    CHECK_EQ_INT(ctx, o.calls, 4);
}

void run_synclink_tests(test_ctx_t *ctx);
void run_synclink_tests(test_ctx_t *ctx)
{
    RUN_TEST(ctx, test_snapshot);
    RUN_TEST(ctx, test_config);
    RUN_TEST(ctx, test_fields);
    RUN_TEST(ctx, test_invalid_data);
    RUN_TEST(ctx, test_capacity);
}
