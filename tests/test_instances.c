#include "fixture.h"

static void result(void *user, uint32_t request, uint8_t id, int status)
{
    port_t *port = user;
    port->request = request;
    port->id = id;
    port->result = status;
    ++port->results;
}

static void test_independent_capacity(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_DATA(small, 3, 3);
    SYNCLINK_DEFINE_DATA(large, 261, 261);
    SYNCLINK_DEFINE_DATA(sink, 0, 3);
    SYNCLINK_DEFINE_DATA(source, 3, 0);
    CHECK_EQ_INT(ctx, synclink_ram_size(NULL), 0);
    CHECK_EQ_INT(ctx, synclink_ram_size(&source), sizeof(source) + SYNCLINK_FRAME_SIZE(3));
    CHECK_EQ_INT(ctx, synclink_ram_size(&sink), sizeof(sink) + SYNCLINK_FRAME_SIZE(3) - 2);
    CHECK_EQ_INT(ctx, synclink_ram_size(&large), sizeof(large) + 2 * SYNCLINK_FRAME_SIZE(261) - 2);
    uint8_t key = 9, copy = 0, data[255];
    memset(data, 0xff, sizeof(data));
    const synclink_field_t fields[] = {
        SYNCLINK_FIELD(1, SYNCLINK_U8, key, SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(2, SYNCLINK_BYTES, data, SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE)
    };
    port_t a = {0}, b = {0};
    synclink_config_t cfg = {SYNCLINK_FIELDS(fields), .write = capture_write, .user = &a};
    /* 一个定长字段都装不下时在配置期拒绝。小链路只开放第一个字段。 */
    CHECK_EQ_INT(ctx, synclink_init(&small, &cfg), SYNCLINK_ERR_OVERFLOW);
    const uint8_t allowed[] = {[1] = SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE};
    synclink_config_t basic = cfg;
    basic.access = allowed;
    basic.access_count = SYNCLINK_COUNT_OF(allowed);
    CHECK_EQ_INT(ctx, synclink_init(&small, &basic), 0);
    cfg.user = &b;
    CHECK_EQ_INT(ctx, synclink_init(&large, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_send_field(&small, 2), SYNCLINK_ERR_ACCESS);
    CHECK_EQ_INT(ctx, a.writes, 0);
    CHECK_EQ_INT(ctx, synclink_send_field(&small, 1), 0);
    CHECK_EQ_INT(ctx, synclink_send_all(&large), 0);
    CHECK(ctx, b.sent.len <= SYNCLINK_FRAME_SIZE(261) && b.sent.len > 261);
    memset(data, 0, sizeof(data));
    key = 0;
    CHECK_EQ_INT(ctx, synclink_feed(&large, b.sent.data, 5), 0);
    CHECK_EQ_INT(ctx, synclink_feed(&small, a.sent.data, 2), 0);
    CHECK_EQ_INT(ctx, synclink_feed(&large, b.sent.data + 5, b.sent.len - 5), 0);
    CHECK_EQ_INT(ctx, key, 9);
    for (size_t i = 0; i < sizeof(data); ++i) CHECK_EQ_INT(ctx, data[i], 255);
    key = 0;
    CHECK_EQ_INT(ctx, synclink_feed(&small, a.sent.data + 2, a.sent.len - 2), 0);
    CHECK_EQ_INT(ctx, key, 9);
    key = 0;
    CHECK_EQ_INT(ctx, deliver(&small, &b.sent), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, key, 0);
    CHECK_EQ_INT(ctx, deliver(&small, &a.sent), 0);
    CHECK_EQ_INT(ctx, key, 9);
    CHECK_EQ_INT(ctx, synclink_send_command(&small, synclink_u8(1, 1), NULL), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_poll(&small), 0);

    CHECK_EQ_INT(ctx, synclink_init(&sink, &cfg), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_init(&source, &cfg), SYNCLINK_ERR_DISABLED);
    const synclink_field_t input = SYNCLINK_FIELD(1, SYNCLINK_U8, copy, SYNCLINK_SUBSCRIBE);
    const synclink_field_t output = SYNCLINK_FIELD(1, SYNCLINK_U8, key, SYNCLINK_PUBLISH);
    synclink_config_t rx = {.fields = &input, .field_count = 1};
    synclink_config_t tx = {.fields = &output, .field_count = 1, .user = &a, .write = capture_write};
    CHECK_EQ_INT(ctx, synclink_init(&sink, &rx), 0);
    CHECK_EQ_INT(ctx, synclink_init(&source, &tx), 0);
    CHECK_EQ_INT(ctx, synclink_send_all(&source), 0);
    CHECK_EQ_INT(ctx, deliver(&sink, &a.sent), 0);
    CHECK_EQ_INT(ctx, copy, key);
    CHECK_EQ_INT(ctx, deliver(&source, &a.sent), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_send_all(&sink), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_heartbeat(&sink), SYNCLINK_ERR_ARGUMENT);
}

static void test_independent_retries(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_CUSTOM(fast, 0, 5, 8, 1, 0);
    SYNCLINK_DEFINE_CUSTOM(slow, 0, 5, 255, 2, 0);
    port_t a = {.now = UINT32_MAX - 2}, b = {.now = 100};
    synclink_config_t cfg = {.user = &a, .now_ms = read_clock, .write = capture_write,
                             .on_result = result, .ack_timeout_ms = 5, .max_attempts = 1};
    CHECK_EQ_INT(ctx, synclink_init(&fast, &cfg), 0);
    cfg.user = &b;
    cfg.ack_timeout_ms = 50;
    cfg.max_attempts = 2;
    cfg.peer_window = 3;
    CHECK_EQ_INT(ctx, synclink_init(&slow, &cfg), 0);

    uint8_t value[255];
    memset(value, 42, sizeof(value));
    uint32_t seq_a = 0, seq_b = 0;
    CHECK_EQ_INT(ctx, synclink_send_command(&fast, synclink_bytes(0, value, 9), NULL),
                 SYNCLINK_ERR_RANGE);
    CHECK_EQ_INT(ctx, synclink_send_command(&fast, synclink_u64(2, UINT64_MAX), &seq_a), 0);
    CHECK_EQ_INT(ctx, synclink_send_command(&fast, synclink_u8(2, 1), NULL), SYNCLINK_ERR_FULL);
    CHECK_EQ_INT(ctx, synclink_send_command(&slow, synclink_bytes(0, value, 255), &seq_b), 0);
    CHECK(ctx, seq_a == 1 && seq_a == seq_b);
    const uint8_t ack[] = {1,0,0,0,0};
    CHECK_EQ_INT(ctx, inject(&slow, SYNCLINK_FRAME_ACK, ack, sizeof(ack)), 0);
    CHECK(ctx, b.results == 1 && !a.results && synclink_pending_count(&fast) == 1);
    CHECK_EQ_INT(ctx, synclink_send_command(&slow, synclink_u8(3, 5), NULL), 0);
    CHECK_EQ_INT(ctx, synclink_send_command(&slow, synclink_bytes(0, value, 255), NULL), 0);
    packet_t original = b.sent;
    memset(value, 0, sizeof(value));
    a.now += 5;
    b.now += 49;
    CHECK_EQ_INT(ctx, synclink_poll(&fast), 0);
    CHECK(ctx, a.writes == 1 && a.results == 1 && a.result == SYNCLINK_ERR_TIMEOUT);
    CHECK_EQ_INT(ctx, synclink_poll(&slow), 0);
    CHECK_EQ_INT(ctx, b.writes, 3);
    ++b.now;
    CHECK_EQ_INT(ctx, synclink_poll(&slow), 0);
    CHECK_EQ_INT(ctx, b.writes, 5);
    CHECK(ctx, b.sent.len == original.len && !memcmp(b.sent.data, original.data, b.sent.len));
    b.now += 50;
    CHECK_EQ_INT(ctx, synclink_poll(&slow), 0);
    CHECK(ctx, b.writes == 5 && b.results == 3 && b.result == SYNCLINK_ERR_TIMEOUT);
    CHECK_EQ_INT(ctx, inject(&fast, SYNCLINK_FRAME_ACK, ack, sizeof(ack)), 0);
    CHECK_EQ_INT(ctx, a.results, 1);
}

static void test_permissions(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_CUSTOM(a, 6, 12, 8, 0, 1);
    SYNCLINK_DEFINE_CUSTOM(b, 6, 12, 8, 0, 4);
    SYNCLINK_DEFINE_DATA(c, 6, 12);
    uint32_t shared = 7;
    uint8_t local = 2;
    char name[40] = {0};
    const synclink_field_t fields[] = {
        SYNCLINK_FIELD(255, SYNCLINK_U32, shared,
                       SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE | SYNCLINK_WRITABLE),
        SYNCLINK_FIELD(1, SYNCLINK_U8, local, SYNCLINK_PUBLISH),
        SYNCLINK_FIELD(3, SYNCLINK_STRING, name, SYNCLINK_SUBSCRIBE)
    };
    const uint8_t access_a[] = {[255] = SYNCLINK_SUBSCRIBE | SYNCLINK_WRITABLE};
    const uint8_t access_b[] = {[255] = SYNCLINK_PUBLISH | SYNCLINK_WRITABLE};
    const uint8_t access_c[] = {[1] = SYNCLINK_PUBLISH};
    port_t pa = {0}, pb = {0}, pc = {0};
    synclink_config_t ca = {SYNCLINK_FIELDS(fields), SYNCLINK_ACCESS(access_a), .user = &pa,
                            .write = capture_write, .on_update = on_update};
    synclink_config_t cb = {SYNCLINK_FIELDS(fields), SYNCLINK_ACCESS(access_b), .user = &pb,
                            .write = capture_write, .on_update = on_update};
    synclink_config_t cc = {SYNCLINK_FIELDS(fields), SYNCLINK_ACCESS(access_c), .user = &pc,
                            .write = capture_write};
    CHECK_EQ_INT(ctx, synclink_init(&a, &ca), 0);
    CHECK_EQ_INT(ctx, synclink_init(&b, &cb), 0);
    CHECK_EQ_INT(ctx, synclink_init(&c, &cc), 0);
    CHECK_EQ_INT(ctx, synclink_send_field(&a, 255), SYNCLINK_ERR_ACCESS);
    CHECK_EQ_INT(ctx, synclink_send_field(&c, 255), SYNCLINK_ERR_ACCESS);
    CHECK_EQ_INT(ctx, synclink_send_all(&c), 0);
    CHECK_EQ_INT(ctx, pc.sent.len, 9);
    CHECK_EQ_INT(ctx, synclink_send_all(&b), 0);
    shared = 0;
    CHECK_EQ_INT(ctx, deliver(&b, &pb.sent), 0);
    CHECK_EQ_INT(ctx, shared, 0);
    CHECK_EQ_INT(ctx, deliver(&a, &pb.sent), 0);
    CHECK(ctx, shared == 7 && pa.updates == 1 && !pb.updates);
    const uint8_t multi[] = {1,0x11,45,255,0x54,8,0,0,0};
    CHECK_EQ_INT(ctx, inject(&a, SYNCLINK_FRAME_DATA, multi, sizeof(multi)), 0);
    CHECK(ctx, shared == 8 && local == 2 && pa.updates == 2);
    CHECK_EQ_INT(ctx, inject(&b, SYNCLINK_FRAME_DATA, multi, sizeof(multi)), 0);
    CHECK_EQ_INT(ctx, pb.updates, 0);

    /* 两路可复用同一请求号。重放结果和过期边界按本链路的窗口独立维护。 */
    uint8_t cmd[] = {1,0,0,0,255,0x54,1,0,0,0};
    CHECK_EQ_INT(ctx, inject(&a, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
    cmd[6] = 2;
    CHECK_EQ_INT(ctx, inject(&b, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
    CHECK(ctx, shared == 2 && pa.updates == 3 && pb.updates == 1);
    CHECK_EQ_INT(ctx, inject(&c, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), SYNCLINK_ERR_DISABLED);
    cmd[0] = 2;
    cmd[6] = 3;
    CHECK_EQ_INT(ctx, inject(&a, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
    CHECK_EQ_INT(ctx, inject(&b, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
    cmd[0] = 1;
    cmd[6] = 1;
    CHECK_EQ_INT(ctx, inject(&a, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
    cmd[6] = 2;
    CHECK_EQ_INT(ctx, inject(&b, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
    CHECK(ctx, shared == 3 && pa.updates == 4 && pb.updates == 2);
    CHECK(ctx, memcmp(pa.sent.data, pb.sent.data, pb.sent.len) != 0);

    /* 有接收窗口但未对该链路授予写权限，返回拒绝 ACK，不得修改共用变量。 */
    const uint8_t read_only[] = {[255] = SYNCLINK_PUBLISH};
    cb.access = read_only;
    cb.access_count = SYNCLINK_COUNT_OF(read_only);
    CHECK_EQ_INT(ctx, synclink_init(&b, &cb), 0);
    CHECK_EQ_INT(ctx, inject(&b, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
    const uint8_t denied[] = {1,0,0,0,3};
    uint8_t ack[SYNCLINK_FRAME_SIZE(5)];
    size_t len;
    CHECK_EQ_INT(ctx, synclink_encode_frame(ack, sizeof(ack), SYNCLINK_FRAME_ACK,
                                            denied, sizeof(denied), &len), 0);
    CHECK(ctx, shared == 3 && pb.sent.len == len && !memcmp(ack, pb.sent.data, len));
}

static void test_invalid_instance(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(link);
    synclink_t empty = {0};
    uint8_t v = 0;
    const synclink_field_t f = SYNCLINK_FIELD(1, SYNCLINK_U8, v, SYNCLINK_SUBSCRIBE);
    synclink_config_t cfg = {.fields = &f, .field_count = 1};
    CHECK_EQ_INT(ctx, synclink_init(&empty, &cfg), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_send_all(&link), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_heartbeat(&link), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_send_command(&link, synclink_u8(2, 3), NULL), SYNCLINK_ERR_ARGUMENT);
    cfg.ack_timeout_ms = UINT32_C(0x80000000);
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_RANGE);
    cfg.ack_timeout_ms = 0;
    cfg.max_attempts = 257;
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_RANGE);
    cfg.max_attempts = 0;
    cfg.peer_window = 1;
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_RANGE);
    cfg.peer_window = 0;
    uint8_t access[] = {0, SYNCLINK_PUBLISH};
    cfg.access = access;
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_ARGUMENT);
    cfg.access_count = SYNCLINK_COUNT_OF(access);
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_ACCESS);
    access[0] = SYNCLINK_SUBSCRIBE;
    access[1] = 0;
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_NOT_FOUND);
    cfg.access_count = 257;
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_ARGUMENT);
    const uint8_t update[] = {1,0x11,6};
    CHECK_EQ_INT(ctx, inject(&link, SYNCLINK_FRAME_DATA, update, sizeof(update)), 0);
    CHECK_EQ_INT(ctx, v, 6);
}

/* 用按绝对请求号查找的参考表核对环形窗口。参考表只在测试里使用。 */
typedef struct {
    uint32_t seq;
    uint8_t id, value;
} item_t;

static bool allowed(void *user, const synclink_value_t *cmd)
{
    (void)user;
    return cmd->value.u8 < 200;
}

static int reference_result(item_t *items, size_t *count, uint32_t *newest, size_t window,
                            item_t next, uint8_t values[4], unsigned *updates)
{
    if (!*newest || (uint32_t)(next.seq - *newest) < UINT32_C(0x80000000)) {
        *newest = next.seq;
    }
    uint32_t age = *newest - next.seq;
    if (age >= window) return SYNCLINK_ERR_STALE;
    bool superseded = false;
    for (size_t i = 0; i < *count; ) {
        item_t old = items[i];
        uint32_t old_age = *newest - old.seq;
        if (old_age >= window) {
            items[i] = items[--*count];
            continue;
        }
        if (old.seq == next.seq) {
            if (old.id != next.id || old.value != next.value) return SYNCLINK_ERR_STALE;
            return old.value < 200 ? SYNCLINK_OK : SYNCLINK_ERR_REJECTED;
        }
        if (old_age < age && old.id == next.id) superseded = true;
        ++i;
    }
    if (superseded) return SYNCLINK_ERR_STALE;
    items[(*count)++] = next;
    if (next.value >= 200) return SYNCLINK_ERR_REJECTED;
    values[next.id] = next.value;
    ++*updates;
    return SYNCLINK_OK;
}

static void test_window_model(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_CUSTOM(one, 0, 7, 8, 0, 1);
    SYNCLINK_DEFINE_CUSTOM(odd, 0, 7, 8, 0, 7);
    SYNCLINK_DEFINE_CUSTOM(maximum, 0, 7, 8, 0, 255);
    const struct { synclink_t *link; unsigned window; } cases[] = {
        {&one, 1}, {&odd, 7}, {&maximum, 255}
    };
    static item_t items[255];
    for (size_t c = 0; c < SYNCLINK_COUNT_OF(cases); ++c) {
        port_t port = {0};
        uint8_t actual[4] = {0}, expected[4] = {0};
        const synclink_field_t fields[] = {
            SYNCLINK_FIELD(0, SYNCLINK_U8, actual[0], SYNCLINK_WRITABLE),
            SYNCLINK_FIELD(1, SYNCLINK_U8, actual[1], SYNCLINK_WRITABLE),
            SYNCLINK_FIELD(2, SYNCLINK_U8, actual[2], SYNCLINK_WRITABLE),
            SYNCLINK_FIELD(3, SYNCLINK_U8, actual[3], SYNCLINK_WRITABLE)
        };
        synclink_config_t cfg = {SYNCLINK_FIELDS(fields), .user = &port, .write = capture_write,
                                 .accept_command = allowed, .on_update = on_update};
        CHECK_EQ_INT(ctx, synclink_init(cases[c].link, &cfg), 0);
        unsigned updates = 0;
        uint32_t newest = 0, r = 42;
        size_t count = 0;
        for (unsigned i = 0; i < 1024; ++i) {
            r = r * UINT32_C(1664525) + UINT32_C(1013904223);
            item_t next = {newest + 1, (uint8_t)((r >> 8) & 3), (uint8_t)(r >> 24)};
            if (!i) next.seq = UINT32_MAX - 3;
            else if (i == 512) next.seq += 256;
            else if (i % 7 == 0) next = items[r % count];
            else if (i % 5 == 0) next.seq -= r % (cases[c].window + 4u);
            else if (i % 4 == 0) next.seq += r % 5u;
            if (!next.seq) next.seq = 1;
            int result_code = reference_result(items, &count, &newest, cases[c].window, next,
                                               expected, &updates);
            uint8_t cmd[] = {(uint8_t)next.seq, (uint8_t)(next.seq >> 8),
                             (uint8_t)(next.seq >> 16), (uint8_t)(next.seq >> 24),
                             next.id, 0x11, next.value};
            CHECK_EQ_INT(ctx, inject(cases[c].link, SYNCLINK_FRAME_CMD, cmd, sizeof(cmd)), 0);
            cmd[4] = (uint8_t)-result_code;
            uint8_t ack[SYNCLINK_FRAME_SIZE(5)];
            size_t len = 0;
            CHECK_EQ_INT(ctx, synclink_encode_frame(ack, sizeof(ack), SYNCLINK_FRAME_ACK,
                                                    cmd, 5, &len), 0);
            CHECK(ctx, port.sent.len == len && !memcmp(ack, port.sent.data, len));
            CHECK(ctx, port.updates == updates && !memcmp(actual, expected, sizeof(actual)));
        }
    }
}

/* 最后一个在途槽的偏移超过 64 KiB，计算帧地址不能截成 uint16_t。 */
static void test_large_pool(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_CUSTOM(link, 0, 5, 255, 255, 0);
    uint8_t bytes[255];
    memset(bytes, 1, sizeof(bytes));
    port_t port = {0};
    synclink_config_t cfg = {.user = &port, .write = capture_write, .now_ms = read_clock,
                             .on_result = result, .peer_window = 255, .max_attempts = 2};
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), 0);
    for (unsigned i = 0; i < 255; ++i) {
        bytes[254] = (uint8_t)i;
        CHECK_EQ_INT(ctx, synclink_send_command(&link, synclink_bytes(9, bytes, 255), NULL), 0);
    }
    packet_t last = port.sent;
    CHECK_EQ_INT(ctx, synclink_pending_count(&link), 255);
    CHECK_EQ_INT(ctx, synclink_send_command(&link, synclink_u8(0, 0), NULL), SYNCLINK_ERR_FULL);
    port.now = SYNCLINK_CMD_ACK_TIMEOUT_MS;
    CHECK_EQ_INT(ctx, synclink_poll(&link), 0);
    CHECK_EQ_INT(ctx, port.writes, 510);
    CHECK(ctx, last.len == port.sent.len && !memcmp(last.data, port.sent.data, last.len));
    const uint8_t ack[] = {255,0,0,0,0};
    CHECK_EQ_INT(ctx, inject(&link, SYNCLINK_FRAME_ACK, ack, sizeof(ack)), 0);
    CHECK(ctx, port.results == 1 && port.request == 255 && !port.result);
    port.now += SYNCLINK_CMD_ACK_TIMEOUT_MS;
    CHECK_EQ_INT(ctx, synclink_poll(&link), 0);
    CHECK(ctx, port.results == 255 && port.result == SYNCLINK_ERR_TIMEOUT);
    CHECK_EQ_INT(ctx, synclink_pending_count(&link), 0);
}

static void test_all_ids(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_DATA(link, 768, 768);
    uint8_t values[256], ids[256];
    synclink_field_t fields[256];
    for (size_t i = 0; i < 256; ++i) {
        values[i] = (uint8_t)i;
        ids[i] = (uint8_t)(255u - i);
        fields[i] = (synclink_field_t)SYNCLINK_FIELD((uint8_t)i, SYNCLINK_U8, values[i],
                                                     SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE);
    }
    port_t port = {0};
    synclink_config_t cfg = {SYNCLINK_FIELDS(fields), .user = &port, .write = capture_write,
                             .on_update = on_update};
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_send_all(&link), 0);
    memset(values, 0, sizeof(values));
    CHECK_EQ_INT(ctx, deliver(&link, &port.sent), 0);
    CHECK(ctx, port.updates == 256 && port.id == 255);
    CHECK_EQ_INT(ctx, synclink_send_fields(&link, ids, 256), 0);
    memset(values, 0xff, sizeof(values));
    CHECK_EQ_INT(ctx, deliver(&link, &port.sent), 0);
    CHECK(ctx, port.updates == 512 && port.id == 255);
    for (size_t i = 0; i < 256; ++i) CHECK_EQ_INT(ctx, values[i], i);
}

void run_instance_tests(test_ctx_t *ctx);
void run_instance_tests(test_ctx_t *ctx)
{
    RUN_TEST(ctx, test_independent_capacity);
    RUN_TEST(ctx, test_independent_retries);
    RUN_TEST(ctx, test_permissions);
    RUN_TEST(ctx, test_invalid_instance);
    RUN_TEST(ctx, test_window_model);
    RUN_TEST(ctx, test_large_pool);
    RUN_TEST(ctx, test_all_ids);
}
