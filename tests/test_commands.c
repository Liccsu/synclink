#include "fixture.h"

typedef struct {
    synclink_t *client, *server;
    port_t tx, rx;
    uint32_t speed;
    uint8_t flag;
    int16_t temp;
    char name[8];
    uint8_t bytes[4];
    synclink_field_t fields[5];
} pair_t;

static bool validate(void *user, const synclink_command_t *cmd)
{
    port_t *port = user;
    ++port->validations;
    if (cmd->id == 4) {
        return !port->reject && cmd->type == SYNCLINK_U32 && cmd->value.u32 <= 15000;
    }
    return !port->reject;
}

static void on_result(void *user, uint32_t request, uint8_t id, int status)
{
    port_t *port = user;
    ++port->results;
    port->result = status;
    port->request = request;
    port->id = id;
}

static void setup_with_client(test_ctx_t *ctx, pair_t *p, uint32_t first, synclink_t *client)
{
    SYNCLINK_DEFINE(server);
    memset(p, 0, sizeof(*p));
    p->client = client;
    p->server = &server;
    p->fields[0] = (synclink_field_t)SYNCLINK_FIELD(4, SYNCLINK_U32, p->speed, SYNCLINK_WRITABLE);
    p->fields[1] = (synclink_field_t)SYNCLINK_FIELD(2, SYNCLINK_BOOL, p->flag, SYNCLINK_WRITABLE);
    p->fields[2] = (synclink_field_t)SYNCLINK_FIELD(3, SYNCLINK_I16, p->temp, SYNCLINK_PUBLISH);
    p->fields[3] = (synclink_field_t)SYNCLINK_FIELD(5, SYNCLINK_STRING, p->name, SYNCLINK_WRITABLE);
    p->fields[4] = (synclink_field_t)SYNCLINK_FIELD(6, SYNCLINK_BYTES, p->bytes, SYNCLINK_WRITABLE);
    synclink_config_t tx = {.user = &p->tx, .write = capture_write, .now_ms = read_clock,
                            .on_result = on_result, .first_request = first};
    synclink_config_t rx = {.user = &p->rx, .write = capture_write, .fields = p->fields,
                            .field_count = SYNCLINK_COUNT_OF(p->fields), .on_update = on_update,
                            .accept_command = validate};
    CHECK_EQ_INT(ctx, synclink_init(p->client, &tx), 0);
    CHECK_EQ_INT(ctx, synclink_init(p->server, &rx), 0);
}

static void setup(test_ctx_t *ctx, pair_t *p, uint32_t first)
{
    SYNCLINK_DEFINE(client);
    setup_with_client(ctx, p, first, &client);
}

static void roundtrip(test_ctx_t *ctx, pair_t *p, synclink_command_t cmd, int status)
{
    uint32_t request = 0;
    unsigned results = p->tx.results;
    CHECK_EQ_INT(ctx, synclink_send_command(p->client, cmd, &request), 0);
    CHECK(ctx, request != 0);
    CHECK_EQ_INT(ctx, synclink_pending_count(p->client), 1);
    CHECK_EQ_INT(ctx, deliver(p->server, &p->tx.sent), 0);
    CHECK_EQ_INT(ctx, deliver(p->client, &p->rx.sent), 0);
    CHECK_EQ_INT(ctx, p->tx.request, request);
    CHECK_EQ_INT(ctx, p->tx.results, results + 1);
    CHECK_EQ_INT(ctx, p->tx.id, cmd.id);
    CHECK_EQ_INT(ctx, p->tx.result, status);
    CHECK_EQ_INT(ctx, synclink_pending_count(p->client), 0);
}

static void test_command_types(test_ctx_t *ctx)
{
    pair_t p;
    setup(ctx, &p, 0);
    roundtrip(ctx, &p, synclink_u32(4, 12000), SYNCLINK_OK);
    const uint8_t cmd[] = {0,3,0x22,1,1,1,5,4,0x54,0xe0,0x2e,1,3,0x3b,0x32,0};
    const uint8_t ack[] = {0,3,0x23,1,1,1,1,3,0xa9,0x5f,0};
    CHECK_EQ_INT(ctx, p.tx.sent.len, sizeof(cmd));
    CHECK_EQ_INT(ctx, p.rx.sent.len, sizeof(ack));
    CHECK(ctx, !memcmp(p.tx.sent.data, cmd, sizeof(cmd)));
    CHECK(ctx, !memcmp(p.rx.sent.data, ack, sizeof(ack)));
    roundtrip(ctx, &p, synclink_u32(4, 15001), SYNCLINK_ERR_REJECTED);
    roundtrip(ctx, &p, synclink_i16(4, -1), SYNCLINK_ERR_TYPE);
    roundtrip(ctx, &p, synclink_i16(3, -1), SYNCLINK_ERR_ACCESS);
    roundtrip(ctx, &p, synclink_f32(99, 0), SYNCLINK_ERR_NOT_FOUND);
    CHECK_EQ_INT(ctx, p.speed, 12000);
    CHECK_EQ_INT(ctx, p.temp, 0);
    CHECK_EQ_INT(ctx, p.rx.validations, 2);
    CHECK_EQ_INT(ctx, p.rx.updates, 1);
    roundtrip(ctx, &p, synclink_bool(2, true), SYNCLINK_OK);
    CHECK_EQ_INT(ctx, p.flag, 1);
    roundtrip(ctx, &p, synclink_string(5, "1234567"), SYNCLINK_OK);
    roundtrip(ctx, &p, synclink_string(5, "12345678"), SYNCLINK_ERR_RANGE);
    CHECK(ctx, !strcmp(p.name, "1234567"));
    roundtrip(ctx, &p, synclink_string(5, ""), SYNCLINK_OK);
    CHECK_EQ_INT(ctx, p.name[0], 0);
    const uint8_t bytes[] = {0, 1, 0, 255};
    roundtrip(ctx, &p, synclink_bytes(6, bytes, sizeof(bytes)), SYNCLINK_OK);
    CHECK(ctx, !memcmp(p.bytes, bytes, sizeof(bytes)));
    roundtrip(ctx, &p, synclink_bytes(6, bytes, 1), SYNCLINK_ERR_TYPE);
}

static void test_lost_ack(test_ctx_t *ctx)
{
    for (int reject = 0; reject < 2; ++reject) {
        pair_t p;
        setup(ctx, &p, 1);
        p.tx.now = UINT32_MAX - 5;
        p.rx.reject = reject != 0;
        p.rx.short_write = true;
        CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_u32(4, 200), NULL), 0);
        packet_t original = p.tx.sent;
        CHECK_EQ_INT(ctx, deliver(p.server, &original), SYNCLINK_ERR_TX);
        packet_t original_ack = p.rx.sent;
        p.rx.reject = !p.rx.reject;
        p.rx.short_write = false;
        p.tx.now += SYNCLINK_CMD_ACK_TIMEOUT_MS - 1;
        CHECK_EQ_INT(ctx, synclink_poll(p.client), SYNCLINK_OK);
        CHECK_EQ_INT(ctx, p.tx.writes, 1);
        ++p.tx.now;
        CHECK_EQ_INT(ctx, synclink_poll(p.client), SYNCLINK_OK);
        CHECK_EQ_INT(ctx, p.tx.writes, 2);
        CHECK(ctx, !memcmp(original.data, p.tx.sent.data, original.len));
        synclink_reset_rx(p.server);
        CHECK_EQ_INT(ctx, deliver(p.server, &p.tx.sent), 0);
        CHECK(ctx, !memcmp(original_ack.data, p.rx.sent.data, original_ack.len));
        CHECK_EQ_INT(ctx, p.rx.validations, 1);
        CHECK_EQ_INT(ctx, p.rx.updates, reject ? 0 : 1);
        CHECK_EQ_INT(ctx, p.speed, reject ? 0 : 200);
        CHECK_EQ_INT(ctx, deliver(p.client, &p.rx.sent), 0);
        CHECK_EQ_INT(ctx, deliver(p.client, &p.rx.sent), 0);
        CHECK_EQ_INT(ctx, p.tx.results, 1);
        CHECK_EQ_INT(ctx, p.tx.result, reject ? SYNCLINK_ERR_REJECTED : SYNCLINK_OK);
        CHECK_EQ_INT(ctx, synclink_pending_count(p.client), 0);
    }
}

static void test_out_of_order(test_ctx_t *ctx)
{
    pair_t p;
    SYNCLINK_DEFINE_CUSTOM(client, 0, 5, 8, 3, 0);
    setup_with_client(ctx, &p, UINT32_MAX - 1, &client);
    packet_t packets[3];
    const synclink_command_t cmds[] = {synclink_u32(4, 200), synclink_bool(2, true),
                                       synclink_u32(4, 400)};
    const uint32_t requests[] = {UINT32_MAX - 1, UINT32_MAX, 1};
    for (size_t i = 0; i < 3; ++i) {
        uint32_t request = 0;
        CHECK_EQ_INT(ctx, synclink_send_command(p.client, cmds[i], &request), 0);
        CHECK_EQ_INT(ctx, request, requests[i]);
        packets[i] = p.tx.sent;
    }
    CHECK_EQ_INT(ctx, synclink_pending_count(p.client), 3);
    for (int i = 2; i >= 0; --i) {
        CHECK_EQ_INT(ctx, deliver(p.server, &packets[i]), 0);
        CHECK_EQ_INT(ctx, deliver(p.client, &p.rx.sent), 0);
        CHECK_EQ_INT(ctx, p.tx.request, requests[i]);
        CHECK_EQ_INT(ctx, p.tx.result, i == 0 ? SYNCLINK_ERR_STALE : SYNCLINK_OK);
    }
    CHECK(ctx, p.speed == 400 && p.flag && p.rx.validations == 2);
    CHECK_EQ_INT(ctx, synclink_pending_count(p.client), 0);
    for (unsigned i = 0; i < SYNCLINK_CMD_WINDOW; ++i) {
        roundtrip(ctx, &p, synclink_u32(4, i), 0);
    }
    CHECK_EQ_INT(ctx, deliver(p.server, &packets[2]), 0);
    CHECK_EQ_INT(ctx, p.speed, SYNCLINK_CMD_WINDOW - 1);
    CHECK_EQ_INT(ctx, p.rx.validations, SYNCLINK_CMD_WINDOW + 2);
}

static void test_timeout_and_window(test_ctx_t *ctx)
{
    pair_t p;
    setup(ctx, &p, 0);
    CHECK_EQ_INT(ctx, synclink_poll(p.client), 0);
    CHECK_EQ_INT(ctx, p.tx.ticks, 0);
    p.tx.short_write = true;
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_u32(4, 0), NULL), SYNCLINK_ERR_TX);
    CHECK_EQ_INT(ctx, synclink_pending_count(p.client), 0);
    p.tx.short_write = false;
    for (unsigned i = 0; i < SYNCLINK_MAX_PENDING; ++i) {
        CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_u32(4, i), NULL), 0);
    }
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_u32(4, 10), NULL), SYNCLINK_ERR_FULL);
    p.tx.short_write = true;
    for (unsigned i = 0; i < SYNCLINK_CMD_MAX_RETRIES; ++i) {
        p.tx.now += SYNCLINK_CMD_ACK_TIMEOUT_MS;
        CHECK_EQ_INT(ctx, synclink_poll(p.client), SYNCLINK_ERR_TX);
        CHECK_EQ_INT(ctx, p.tx.results, 0);
    }
    CHECK_EQ_INT(ctx, p.tx.writes, 1 + SYNCLINK_MAX_PENDING * (1 + SYNCLINK_CMD_MAX_RETRIES));
    p.tx.now += SYNCLINK_CMD_ACK_TIMEOUT_MS;
    CHECK_EQ_INT(ctx, synclink_poll(p.client), 0);
    CHECK_EQ_INT(ctx, p.tx.results, SYNCLINK_MAX_PENDING);
    CHECK_EQ_INT(ctx, p.tx.result, SYNCLINK_ERR_TIMEOUT);
    CHECK_EQ_INT(ctx, synclink_pending_count(p.client), 0);

    setup(ctx, &p, 1);
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_bool(2, true), NULL), 0);
    for (unsigned i = 1; i < SYNCLINK_CMD_WINDOW; ++i) {
        CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_u32(4, i), NULL), 0);
        CHECK_EQ_INT(ctx, deliver(p.server, &p.tx.sent), 0);
        CHECK_EQ_INT(ctx, deliver(p.client, &p.rx.sent), 0);
    }
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_u32(4, 10), NULL), SYNCLINK_ERR_FULL);
    p.tx.now += SYNCLINK_CMD_ACK_TIMEOUT_MS;
    CHECK_EQ_INT(ctx, synclink_poll(p.client), 0);
    CHECK_EQ_INT(ctx, deliver(p.server, &p.tx.sent), 0);
    CHECK_EQ_INT(ctx, deliver(p.client, &p.rx.sent), 0);
    CHECK(ctx, p.flag && !synclink_pending_count(p.client));
}

static void test_invalid_commands(test_ctx_t *ctx)
{
    pair_t p;
    setup(ctx, &p, 1);
    CHECK_EQ_INT(ctx, synclink_send_field(p.client, 1), SYNCLINK_ERR_NOT_FOUND);
    synclink_command_t cmd = synclink_bytes(6, p.bytes, SIZE_MAX);
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, cmd, NULL), SYNCLINK_ERR_RANGE);
    cmd = synclink_bool(2, true);
    cmd.value.boolean = 2;
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, cmd, NULL), SYNCLINK_ERR_RANGE);
    cmd.type = (synclink_dtype_t)0;
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, cmd, NULL), SYNCLINK_ERR_TYPE);
    CHECK_EQ_INT(ctx, synclink_send_command(NULL, cmd, NULL), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_poll(NULL), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_string(5, NULL), NULL),
                 SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_send_command(p.server, synclink_u32(4, 1), NULL), SYNCLINK_ERR_CLOCK);
    CHECK_EQ_INT(ctx, synclink_send_command(p.client, synclink_u32(4, 1), NULL), 0);
    uint8_t ack[] = {1,0,0,0,0xff,0};
    CHECK_EQ_INT(ctx, inject(p.client, SYNCLINK_FRAME_ACK, ack, 5), SYNCLINK_ERR_FRAME);
    ack[4] = 0;
    CHECK_EQ_INT(ctx, inject(p.client, SYNCLINK_FRAME_ACK, ack, 6), SYNCLINK_ERR_FRAME);
    CHECK_EQ_INT(ctx, inject(p.client, SYNCLINK_FRAME_ACK, ack, 4), SYNCLINK_ERR_FRAME);
    ack[0] = 2;
    CHECK_EQ_INT(ctx, inject(p.client, SYNCLINK_FRAME_ACK, ack, 5), 0);
    CHECK_EQ_INT(ctx, synclink_pending_count(p.client), 1);
    CHECK_EQ_INT(ctx, p.tx.results, 0);
    uint8_t bad[] = {0,0,0,0,4,0x51,7,8};
    CHECK_EQ_INT(ctx, inject(p.server, SYNCLINK_FRAME_CMD, bad, 7), SYNCLINK_ERR_FRAME);
    CHECK_EQ_INT(ctx, inject(p.server, SYNCLINK_FRAME_CMD, bad, 3), SYNCLINK_ERR_FRAME);
    bad[0] = 1;
    CHECK_EQ_INT(ctx, inject(p.server, SYNCLINK_FRAME_CMD, bad, 8), SYNCLINK_ERR_FRAME);
    CHECK_EQ_INT(ctx, inject(p.server, SYNCLINK_FRAME_CMD, bad, 6), SYNCLINK_ERR_FRAME);
    CHECK_EQ_INT(ctx, p.rx.writes, 0);
    CHECK_EQ_INT(ctx, inject(p.server, SYNCLINK_FRAME_CMD, bad, 7), 0);
    CHECK_EQ_INT(ctx, p.rx.validations, 0);
    CHECK_EQ_INT(ctx, p.rx.updates, 0);
    CHECK_EQ_INT(ctx, deliver(p.client, &p.rx.sent), 0);
    CHECK_EQ_INT(ctx, p.tx.result, SYNCLINK_ERR_TYPE);
}

static void test_request_reuse(test_ctx_t *ctx)
{
    pair_t p;
    setup(ctx, &p, 1);
    roundtrip(ctx, &p, synclink_u32(4, 60), SYNCLINK_OK);
    synclink_config_t tx = {.write = capture_write, .now_ms = read_clock, .user = &p.tx,
                            .on_result = on_result};
    CHECK_EQ_INT(ctx, synclink_init(p.client, &tx), SYNCLINK_OK);
    roundtrip(ctx, &p, synclink_u32(4, 90), SYNCLINK_ERR_STALE);
    CHECK(ctx, p.speed == 60 && p.rx.validations == 1);
    tx.first_request = 1000;
    CHECK_EQ_INT(ctx, synclink_init(p.client, &tx), SYNCLINK_OK);
    roundtrip(ctx, &p, synclink_u32(4, 90), SYNCLINK_OK);
    CHECK(ctx, p.speed == 90 && p.rx.validations == 2);
}

typedef struct {
    synclink_t *peer;
    int status;
    unsigned count;
} direct_t;

static size_t direct_write(void *user, const uint8_t *data, size_t len)
{
    direct_t *direct = user;
    return synclink_feed(direct->peer, data, len) == SYNCLINK_OK ? len : 0;
}

static uint32_t direct_clock(void *user)
{
    (void)user;
    return 0;
}

static void direct_result(void *user, uint32_t request, uint8_t id, int status)
{
    direct_t *d = user;
    (void)request; (void)id;
    ++d->count;
    d->status = status;
}

static void test_immediate_ack(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(a);
    SYNCLINK_DEFINE(b);
    direct_t first = {&b, -1, 0}, second = {&a, -1, 0};
    uint32_t value = 0;
    const synclink_field_t f = SYNCLINK_FIELD(1, SYNCLINK_U32, value, SYNCLINK_WRITABLE);
    synclink_config_t tx = {.user = &first, .write = direct_write, .now_ms = direct_clock,
                            .on_result = direct_result};
    synclink_config_t rx = {.user = &second, .write = direct_write, .fields = &f, .field_count = 1};
    CHECK_EQ_INT(ctx, synclink_init(&a, &tx), 0);
    CHECK_EQ_INT(ctx, synclink_init(&b, &rx), 0);
    for (uint32_t i = 1; i <= 512; ++i) {
        CHECK_EQ_INT(ctx, synclink_send_command(&a, synclink_u32(1, i), NULL), SYNCLINK_OK);
        CHECK_EQ_INT(ctx, synclink_pending_count(&a), 0);
        CHECK(ctx, value == i && first.count == i && first.status == 0);
    }
}

void run_command_tests(test_ctx_t *ctx);
void run_command_tests(test_ctx_t *ctx)
{
    RUN_TEST(ctx, test_request_reuse);
    RUN_TEST(ctx, test_immediate_ack);
    RUN_TEST(ctx, test_command_types);
    RUN_TEST(ctx, test_lost_ack);
    RUN_TEST(ctx, test_out_of_order);
    RUN_TEST(ctx, test_timeout_and_window);
    RUN_TEST(ctx, test_invalid_commands);
}
