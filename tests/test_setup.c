#include "fixture.h"

static void test_budget(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_PUBLISHER(short_tx, 5);
    SYNCLINK_DEFINE_PUBLISHER(output, 6);
    SYNCLINK_DEFINE_SUBSCRIBER(input, 5);
    SYNCLINK_DEFINE_CUSTOM(commands, 0, 9, 8, 0, 1);
    uint32_t a = 42, b = 7;
    synclink_field_t fields[] = {
        SYNCLINK_FIELD(0, SYNCLINK_U32, a, SYNCLINK_PUBLISH),
        SYNCLINK_FIELD(255, SYNCLINK_U32, b, SYNCLINK_PUBLISH)
    };
    port_t port = {0};
    synclink_config_t cfg = {SYNCLINK_FIELDS(fields), .write = capture_write, .user = &port};
    synclink_report_t r;
    CHECK_EQ_INT(ctx, synclink_check(&short_tx, &cfg, &r), SYNCLINK_ERR_OVERFLOW);
    CHECK(ctx, r.item == SYNCLINK_CHECK_TX && r.field_id == 0 && r.type == SYNCLINK_U32);
    CHECK(ctx, r.required == 6 && r.available == 5);
    CHECK_EQ_INT(ctx, synclink_init(&short_tx, &cfg), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, synclink_check(&output, &cfg, &r), 0);
    CHECK(ctx, r.field_id == SYNCLINK_NO_FIELD && r.item == SYNCLINK_CHECK_OK);
    CHECK(ctx, r.tx_single == 6 && r.tx_all == 12 && r.tx_capacity == 6 && !r.rx_single);
    CHECK_EQ_INT(ctx, synclink_send_all(&output), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_open(&output, fields, capture_write, &port), 0);
    CHECK_EQ_INT(ctx, synclink_send_all(&output), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, port.writes, 0);
    CHECK_EQ_INT(ctx, synclink_send_field(&output, 255), 0);
    CHECK_EQ_INT(ctx, port.writes, 1);

    fields[1].id = 0;
    CHECK_EQ_INT(ctx, synclink_check(&output, &cfg, &r), SYNCLINK_ERR_DUP_ID);
    CHECK(ctx, r.field_id == 0 && r.item == SYNCLINK_CHECK_FIELD);
    fields[1].id = 255;
    fields[1].type = SYNCLINK_U64;
    CHECK_EQ_INT(ctx, synclink_check(&output, &cfg, &r), SYNCLINK_ERR_TYPE);
    CHECK(ctx, r.type == SYNCLINK_U64 && r.field_id == 255 && r.required == 8 && r.available == 4);
    fields[1].type = SYNCLINK_U32;
    const uint8_t allowed[] = {SYNCLINK_PUBLISH};
    cfg.access = allowed;
    cfg.access_count = SYNCLINK_COUNT_OF(allowed);
    CHECK_EQ_INT(ctx, synclink_check(&output, &cfg, &r), 0);
    CHECK_EQ_INT(ctx, r.tx_all, 6);
    cfg.access = NULL;
    cfg.access_count = 0;
    cfg.fields = &fields[1];
    cfg.field_count = 1;
    fields[1].access = SYNCLINK_SUBSCRIBE;
    CHECK_EQ_INT(ctx, synclink_check(&input, &cfg, &r), SYNCLINK_ERR_OVERFLOW);
    CHECK(ctx, r.item == SYNCLINK_CHECK_RX && r.field_id == 255 && r.required == 6 && r.available == 5);
    fields[1].access |= SYNCLINK_WRITABLE;
    CHECK_EQ_INT(ctx, synclink_check(&commands, &cfg, &r), SYNCLINK_ERR_OVERFLOW);
    CHECK(ctx, r.item == SYNCLINK_CHECK_RX && r.required == 10 && r.available == 9);
    SYNCLINK_DEFINE_SMALL(full);
    CHECK_EQ_INT(ctx, synclink_check(&full, &cfg, &r), 0);
    CHECK(ctx, r.direct_write_id == 255 && r.rx_single == 10 && r.rx_capacity == 64);
    CHECK_EQ_INT(ctx, port.writes, 1);
}

static bool allow(void *user, const synclink_value_t *value)
{
    (void)user;
    (void)value;
    return true;
}

static void test_preflight(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(link);
    SYNCLINK_DEFINE_DATA(plain, 16, 16);
    port_t port = {0};
    synclink_config_t cfg = {.send_commands = true, .user = &port};
    synclink_report_t r;
    CHECK_EQ_INT(ctx, synclink_check(NULL, &cfg, &r), SYNCLINK_ERR_ARGUMENT);
    CHECK(ctx, r.item == SYNCLINK_CHECK_CONFIG && r.field_id == SYNCLINK_NO_FIELD);
    CHECK_EQ_INT(ctx, synclink_check(&plain, &cfg, &r), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, r.item, SYNCLINK_CHECK_COMMAND_TX);
    const synclink_config_t guard = {.accept_command = allow};
    CHECK_EQ_INT(ctx, synclink_check(&plain, &guard, &r), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, r.item, SYNCLINK_CHECK_COMMAND_RX);
    CHECK_EQ_INT(ctx, synclink_check(&link, &cfg, &r), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, r.item, SYNCLINK_CHECK_WRITE);
    cfg.write = capture_write;
    CHECK_EQ_INT(ctx, synclink_check(&link, &cfg, &r), SYNCLINK_ERR_CLOCK);
    CHECK_EQ_INT(ctx, r.item, SYNCLINK_CHECK_CLOCK);
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_CLOCK);
    cfg.now_ms = read_clock;
    CHECK_EQ_INT(ctx, synclink_check(&link, &cfg, &r), 0);
    CHECK(ctx, r.rx_single == 5 && !port.ticks);
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_send_command(&link, synclink_u32(1, 4), NULL), 0);
    cfg.send_commands = false;
    cfg.now_ms = NULL;
    cfg.max_attempts = 1;
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), SYNCLINK_ERR_CLOCK);
    CHECK_EQ_INT(ctx, synclink_pending_count(&link), 1);
    cfg.max_attempts = 0;
    cfg.peer_window = 1;
    CHECK_EQ_INT(ctx, synclink_check(&link, &cfg, &r), SYNCLINK_ERR_RANGE);
    CHECK(ctx, r.item == SYNCLINK_CHECK_WINDOW && r.required == 2 && r.available == 1);
    cfg.peer_window = 0;
    CHECK_EQ_INT(ctx, synclink_check(&link, &cfg, &r), 0);
    CHECK(ctx, r.tx_all == 0 && r.rx_single == 0 && r.item == SYNCLINK_CHECK_OK);
    CHECK_EQ_INT(ctx, synclink_pending_count(&link), 1);
    for (int i = SYNCLINK_CHECK_OK; i <= SYNCLINK_CHECK_WINDOW; ++i) {
        CHECK(ctx, strcmp(synclink_check_name((synclink_check_t)i),
                          synclink_check_name((synclink_check_t)1000)) != 0);
    }
}

static void test_variable_sizes(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_DATA(link, 2, 2);
    char a[15] = "", b[16] = "";
    const synclink_field_t fields[] = {
        SYNCLINK_FIELD(7, SYNCLINK_STRING, a, SYNCLINK_PUBLISH),
        SYNCLINK_FIELD(8, SYNCLINK_STRING, b, SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE)
    };
    port_t port = {0};
    synclink_config_t cfg = {SYNCLINK_FIELDS(fields), .write = capture_write, .user = &port};
    synclink_report_t r;
    CHECK_EQ_INT(ctx, synclink_check(&link, &cfg, &r), 0);
    CHECK(ctx, r.tx_single == 18 && r.tx_all == 34 && r.rx_single == 18);
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_send_field(&link, 8), 0);
    b[0] = 'x';
    CHECK_EQ_INT(ctx, synclink_send_field(&link, 8), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, port.writes, 1);
    SYNCLINK_DEFINE_PUBLISHER(large, 258);
    uint8_t bytes[255] = {0};
    synclink_field_t many[256];
    for (size_t i = 0; i < SYNCLINK_COUNT_OF(many); ++i) {
        many[i] = (synclink_field_t)SYNCLINK_FIELD((uint8_t)i, SYNCLINK_BYTES, bytes, SYNCLINK_PUBLISH);
    }
    synclink_config_t all = {SYNCLINK_FIELDS(many), .write = capture_write, .user = &port};
    CHECK_EQ_INT(ctx, synclink_check(&large, &all, &r), 0);
    CHECK(ctx, r.tx_all == 66048 && r.tx_single == 258);
}

static void test_presets(test_ctx_t *ctx)
{
    enum { PORT_TX = 64, PORT_RX = 64, PORT_VALUE = 16, PORT_PENDING = 1, PORT_WINDOW = 4 };
    SYNCLINK_DEFINE_PROFILE(named, PORT);
    SYNCLINK_DEFINE_SMALL(small);
    SYNCLINK_DEFINE(regular);
    SYNCLINK_DEFINE_PUBLISHER(sender, 6);
    SYNCLINK_DEFINE_SUBSCRIBER(receiver, 6);
    CHECK_EQ_INT(ctx, synclink_ram_size(&small), synclink_ram_size(&named));
    CHECK(ctx, synclink_ram_size(&small) < synclink_ram_size(&regular));
    CHECK_EQ_INT(ctx, synclink_ram_size(&sender), sizeof(sender) + 12);
    CHECK_EQ_INT(ctx, synclink_ram_size(&receiver), sizeof(receiver) + 10);
    synclink_config_t empty = {0};
    CHECK_EQ_INT(ctx, synclink_init(&sender, &empty), 0);
    CHECK_EQ_INT(ctx, synclink_pending_count(&sender), 0);
    CHECK_EQ_INT(ctx, synclink_poll(&sender), 0);
}

int main(void)
{
    test_ctx_t ctx = {0};
    RUN_TEST(&ctx, test_budget);
    RUN_TEST(&ctx, test_preflight);
    RUN_TEST(&ctx, test_variable_sizes);
    RUN_TEST(&ctx, test_presets);
    return ctx.failures != 0;
}
