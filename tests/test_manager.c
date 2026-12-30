#include "fixture.h"
#include "synclink_manager.h"
#include "synclink_schema.h"

typedef struct {
    packet_t log[8];
    unsigned writes, fail_at;
    synclink_manager_t *reenter;
    uint8_t *value;
    int mark_rc, process_rc, send_rc, publish_rc;
    int init_rc, command_rc, heartbeat_rc;
} channel_t;

static size_t write_log(void *user, const uint8_t *data, size_t len)
{
    channel_t *ch = user;
    unsigned i = ch->writes++;
    if (i >= SYNCLINK_COUNT_OF(ch->log) || len > sizeof(ch->log[i].data)) return 0;
    if (ch->reenter) {
        synclink_manager_t *manager = ch->reenter;
        ch->reenter = NULL;
        *ch->value = 99;
        ch->mark_rc = synclink_mark_changed(manager, 1);
        ch->process_rc = synclink_process(manager);
        ch->publish_rc = synclink_publish_all(manager);
        synclink_t *link = manager->peers[0].link;
        synclink_config_t cfg = {0};
        ch->send_rc = synclink_send_all(link);
        ch->init_rc = synclink_init(link, &cfg);
        ch->command_rc = synclink_send_command(link, synclink_u8(1, 2), NULL);
        ch->heartbeat_rc = synclink_heartbeat(link);
    }
    ch->log[i].len = len;
    memcpy(ch->log[i].data, data, len);
    return ch->fail_at == ch->writes ? 0 : len;
}

static void test_routing(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_DATA(a, 3, 0);
    SYNCLINK_DEFINE_DATA(b, 9, 0);
    SYNCLINK_DEFINE_DATA(rx, 0, 9);
    uint8_t v[3] = {10,20,30}, m[3] = {0};
    const synclink_field_t tx[] = {
        SYNCLINK_FIELD(0, SYNCLINK_U8, v[0], SYNCLINK_PUBLISH),
        SYNCLINK_FIELD(1, SYNCLINK_U8, v[1], SYNCLINK_PUBLISH),
        SYNCLINK_FIELD(255, SYNCLINK_U8, v[2], SYNCLINK_PUBLISH)
    };
    const synclink_field_t dest[] = {
        SYNCLINK_FIELD(0, SYNCLINK_U8, m[0], SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(1, SYNCLINK_U8, m[1], SYNCLINK_SUBSCRIBE),
        SYNCLINK_FIELD(255, SYNCLINK_U8, m[2], SYNCLINK_SUBSCRIBE)
    };
    const uint8_t access[] = {SYNCLINK_PUBLISH, SYNCLINK_PUBLISH};
    channel_t pa = {0}, pb = {0};
    synclink_config_t ca = {SYNCLINK_FIELDS(tx), SYNCLINK_ACCESS(access),
                            .write = write_log, .user = &pa};
    synclink_config_t cb = {SYNCLINK_FIELDS(tx), .write = write_log, .user = &pb};
    synclink_config_t cr = {SYNCLINK_FIELDS(dest)};
    CHECK_EQ_INT(ctx, synclink_init(&a, &ca), 0);
    CHECK_EQ_INT(ctx, synclink_init(&b, &cb), 0);
    CHECK_EQ_INT(ctx, synclink_init(&rx, &cr), 0);
    synclink_manager_t mgr = {0};
    synclink_peer_t peers[] = {{.link = &a}, {.link = &b}, {.link = &rx}};
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, SYNCLINK_COUNT_OF(peers)), 0);
    CHECK_EQ_INT(ctx, synclink_publish(&mgr, 4), SYNCLINK_ERR_NOT_FOUND);
    CHECK_EQ_INT(ctx, synclink_mark_changed(&mgr, 4), SYNCLINK_ERR_NOT_FOUND);
    CHECK_EQ_INT(ctx, synclink_publish_all(&mgr), 0);
    CHECK(ctx, pa.writes == 2 && pb.writes == 1 && !peers[2].status);
    CHECK_EQ_INT(ctx, deliver(&rx, &pa.log[0]), 0);
    CHECK_EQ_INT(ctx, deliver(&rx, &pa.log[1]), 0);
    CHECK(ctx, m[0] == 10 && m[1] == 20 && m[2] == 0);
    CHECK_EQ_INT(ctx, deliver(&rx, &pb.log[0]), 0);
    CHECK(ctx, !memcmp(v, m, sizeof(v)));
    CHECK_EQ_INT(ctx, synclink_publish(&mgr, 255), 0);
    CHECK(ctx, pa.writes == 2 && pb.writes == 2);

    /* 第二帧短写。后一路仍然成功，下轮只重试尚未写出的那一帧。 */
    pa.fail_at = 4;
    v[0] = 11;
    v[1] = 22;
    CHECK_EQ_INT(ctx, synclink_mark_changed(&mgr, 0), 0);
    CHECK_EQ_INT(ctx, synclink_mark_changed(&mgr, 1), 0);
    v[1] = 33;
    CHECK_EQ_INT(ctx, synclink_mark_changed(&mgr, 1), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), SYNCLINK_ERR_TX);
    CHECK(ctx, pa.writes == 4 && pb.writes == 3 && peers[0].status == SYNCLINK_ERR_TX);
    CHECK(ctx, !peers[1].status && !peers[2].status);
    CHECK_EQ_INT(ctx, deliver(&rx, &pb.log[2]), 0);
    CHECK(ctx, m[0] == 11 && m[1] == 33);
    memset(m, 0, sizeof(m));
    v[1] = 44;
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, pa.writes == 5 && pb.writes == 3 && !peers[0].status);
    CHECK_EQ_INT(ctx, deliver(&rx, &pa.log[4]), 0);
    CHECK(ctx, !m[0] && m[1] == 44 && !m[2]);

    /* 立即发布同时消除该路尚未发送的标记，失败的路保留标记。 */
    pa.fail_at = 6;
    CHECK_EQ_INT(ctx, synclink_mark_changed(&mgr, 1), 0);
    CHECK_EQ_INT(ctx, synclink_publish(&mgr, 1), SYNCLINK_ERR_TX);
    CHECK(ctx, pa.writes == 6 && pb.writes == 4);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, pa.writes == 7 && pb.writes == 4);

    /* 首帧失败时不得发出后面的帧，另一条链路仍然可以发布全量。 */
    pa.fail_at = 8;
    CHECK_EQ_INT(ctx, synclink_publish_all(&mgr), SYNCLINK_ERR_TX);
    CHECK(ctx, pa.writes == 8 && pb.writes == 5);
}

static void test_mid_write_changes(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_SIZED(a, 6, 6);
    synclink_manager_t mgr = {0};
    uint8_t v = 7;
    const synclink_field_t f = SYNCLINK_FIELD(1, SYNCLINK_U8, v, SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE);
    channel_t ch = {.reenter = &mgr, .value = &v};
    synclink_config_t cfg = {.write = write_log, .user = &ch, .fields = &f, .field_count = 1};
    CHECK_EQ_INT(ctx, synclink_init(&a, &cfg), 0);
    synclink_peer_t peer = {.link = &a};
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, &peer, 1), 0);
    CHECK_EQ_INT(ctx, synclink_mark_changed(&mgr, 1), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, ch.writes == 1 && v == 99 && ch.mark_rc == 0);
    CHECK(ctx, ch.process_rc == SYNCLINK_ERR_BUSY && ch.publish_rc == SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, ch.send_rc, SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, ch.init_rc, SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, ch.heartbeat_rc, SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, ch.command_rc, SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK_EQ_INT(ctx, ch.writes, 2);
    CHECK_EQ_INT(ctx, deliver(&a, &ch.log[0]), 0);
    CHECK_EQ_INT(ctx, v, 7);
    CHECK_EQ_INT(ctx, deliver(&a, &ch.log[1]), 0);
    CHECK_EQ_INT(ctx, v, 99);
    ch.reenter = &mgr;
    CHECK_EQ_INT(ctx, synclink_send_all(&a), 0);
    CHECK_EQ_INT(ctx, ch.publish_rc, SYNCLINK_ERR_BUSY);
}

static void test_invalid_value(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_DATA(link, 4, 0);
    char text[8] = "long";
    uint8_t flag = 2;
    uint16_t value = 17;
    const synclink_field_t fields[] = {
        SYNCLINK_FIELD(0, SYNCLINK_STRING, text, SYNCLINK_PUBLISH),
        SYNCLINK_FIELD(1, SYNCLINK_BOOL, flag, SYNCLINK_PUBLISH),
        SYNCLINK_FIELD(2, SYNCLINK_U16, value, SYNCLINK_PUBLISH)
    };
    port_t port = {0};
    synclink_config_t cfg = {SYNCLINK_FIELDS(fields), .write = capture_write, .user = &port};
    CHECK_EQ_INT(ctx, synclink_init(&link, &cfg), 0);
    synclink_manager_t mgr = {0};
    synclink_peer_t peer = {.link = &link};
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, &peer, 1), 0);
    for (uint8_t i = 0; i < 3; ++i) CHECK_EQ_INT(ctx, synclink_mark_changed(&mgr, i), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, port.writes, 1);
    text[0] = 0;
    CHECK_EQ_INT(ctx, synclink_process(&mgr), SYNCLINK_ERR_RANGE);
    CHECK_EQ_INT(ctx, port.writes, 2);
    flag = 1;
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK_EQ_INT(ctx, port.writes, 3);
}

static void state_changed(void *user, bool online)
{
    port_t *port = user;
    ++port->updates;
    port->id = online ? 1 : 0;
}

static void command_result(void *user, uint32_t seq, uint8_t id, int status)
{
    port_t *port = user;
    (void)id;
    port->request = seq;
    port->result = status;
    ++port->results;
}

static void test_timers(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(a);
    SYNCLINK_DEFINE(b);
    port_t pa = {.now = UINT32_MAX - 3}, pb = {.now = 500};
    synclink_config_t ca = {.write = capture_write, .user = &pa, .now_ms = read_clock,
                            .on_result = command_result, .max_attempts = 2, .ack_timeout_ms = 5};
    synclink_config_t cb = {.write = capture_write, .user = &pb, .now_ms = read_clock,
                            .on_result = command_result, .max_attempts = 1, .ack_timeout_ms = 8};
    CHECK_EQ_INT(ctx, synclink_init(&a, &ca), 0);
    CHECK_EQ_INT(ctx, synclink_init(&b, &cb), 0);
    synclink_manager_t mgr = {0};
    synclink_peer_t peers[] = {
        {.link = &a, .offline_ms = 10, .on_state = state_changed},
        {.link = &b, .heartbeat_ms = 20}
    };
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 2), 0);
    CHECK(ctx, !pa.ticks && pb.ticks == 1 && !peers[0].online);
    CHECK_EQ_INT(ctx, synclink_heartbeat(&b), 0);
    packet_t good = pb.sent;
    CHECK_EQ_INT(ctx, good.len, 6);
    CHECK_EQ_INT(ctx, synclink_feed(&a, good.data, 2), 0);
    CHECK(ctx, !peers[0].online && !pa.updates);
    CHECK_EQ_INT(ctx, synclink_feed(&a, good.data + 2, good.len - 2), 0);
    CHECK(ctx, peers[0].online && pa.updates == 1 && pa.id == 1);
    CHECK_EQ_INT(ctx, synclink_send_command(&a, synclink_u8(0, 1), NULL), 0);
    CHECK_EQ_INT(ctx, synclink_send_command(&b, synclink_u8(0, 2), NULL), 0);
    pa.now += 5;
    pb.now += 8;
    pa.short_write = true;
    CHECK_EQ_INT(ctx, synclink_process(&mgr), SYNCLINK_ERR_TX);
    CHECK(ctx, peers[0].status == SYNCLINK_ERR_TX && !peers[1].status);
    CHECK(ctx, pa.writes == 2 && pb.writes == 2 && pb.results == 1);
    CHECK(ctx, pb.result == SYNCLINK_ERR_TIMEOUT && !pa.results);
    pa.short_write = false;
    packet_t bad = good;
    bad.data[2] ^= 1;
    CHECK_EQ_INT(ctx, synclink_feed(&a, bad.data, bad.len), SYNCLINK_ERR_CRC);
    CHECK_EQ_INT(ctx, peers[0].last_rx_ms, UINT32_MAX - 3);
    pa.now += 5;
    pb.now += 12;
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, !peers[0].online && pa.updates == 2 && !pa.id);
    CHECK(ctx, pa.results == 1 && pa.result == SYNCLINK_ERR_TIMEOUT);
    CHECK(ctx, pb.writes == 3 && pb.sent.len == good.len);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, pa.updates == 2 && pb.writes == 3);

    /* 一批中的错误仍然上报，后续好帧恢复在线，重复好帧不重复回调。 */
    memcpy(bad.data + bad.len, good.data, good.len);
    CHECK_EQ_INT(ctx, synclink_feed(&a, bad.data, bad.len + good.len),
                 SYNCLINK_ERR_CRC);
    CHECK_EQ_INT(ctx, synclink_feed(&a, good.data, good.len), 0);
    CHECK(ctx, peers[0].online && pa.updates == 3 && pa.id == 1);
    CHECK_EQ_INT(ctx, synclink_feed(&b, good.data, good.len), 0);
    CHECK(ctx, !peers[1].online && !pb.updates);
}

static void test_config(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_DATA(a, 8, 8);
    SYNCLINK_DEFINE_DATA(b, 8, 0);
    synclink_manager_t mgr = {0};
    synclink_peer_t peers[] = {{.link = &a}, {.link = &a}};
    CHECK_EQ_INT(ctx, synclink_process(NULL), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_publish_all(&mgr), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_mark_changed(NULL, 0), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_manager_deinit(NULL), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 2), SYNCLINK_ERR_ARGUMENT);
    port_t port = {0};
    synclink_config_t cfg = {.user = &port};
    CHECK_EQ_INT(ctx, synclink_init(&a, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 0), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, NULL, 2), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 2), SYNCLINK_ERR_DUP_LINK);
    peers[0].on_state = state_changed;
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 1), SYNCLINK_ERR_ARGUMENT);
    peers[0].offline_ms = UINT32_MAX;
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 1), SYNCLINK_ERR_RANGE);
    peers[0].offline_ms = 10;
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 1), SYNCLINK_ERR_CLOCK);
    CHECK_EQ_INT(ctx, synclink_manager_deinit(&mgr), SYNCLINK_ERR_ARGUMENT);
    cfg.now_ms = read_clock;
    CHECK_EQ_INT(ctx, synclink_init(&a, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_init(&b, &cfg), 0);
    peers[0].heartbeat_ms = 5;
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 1), SYNCLINK_ERR_ARGUMENT);
    peers[0].link = &b;
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 1), SYNCLINK_ERR_DISABLED);
    peers[0].link = &a;
    peers[0].heartbeat_ms = 0;
    CHECK_EQ_INT(ctx, synclink_manager_init(&mgr, peers, 1), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK_EQ_INT(ctx, port.ticks, 0);
}

SL_FIELD(LEVEL, 7, U32);
SL_STRING(LABEL, 255, 16);

static void test_set(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_PUBLISHER(a, 6);
    SYNCLINK_DEFINE_PUBLISHER(b, 32);
    LEVEL_t level = 0, other = 0;
    LABEL_t label = "x";
    const synclink_field_t table[] = {
        SL_BIND(LEVEL, level, SYNCLINK_PUBLISH),
        SL_BIND(LABEL, label, SYNCLINK_PUBLISH)
    };
    const synclink_field_t separate[] = {SL_BIND(LEVEL, other, SYNCLINK_PUBLISH)};
    port_t pa = {0}, pb = {0};
    synclink_manager_t mgr = {0};
    synclink_peer_t peers[] = {{.link = &a}, {.link = &b}};
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LEVEL, 1), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_open(&a, table, capture_write, &pa), 0);
    CHECK_EQ_INT(ctx, synclink_open(&b, table, capture_write, &pb), 0);
    CHECK_EQ_INT(ctx, synclink_manage(&mgr, peers), 0);
    CHECK_EQ_INT(ctx, synclink_set_value(&mgr, synclink_i32(LEVEL, 5)), SYNCLINK_ERR_TYPE);
    CHECK_EQ_INT(ctx, synclink_set_value(&mgr, synclink_u32(3, 5)), SYNCLINK_ERR_NOT_FOUND);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LABEL, "12345"), SYNCLINK_ERR_OVERFLOW);
    CHECK(ctx, !strcmp(label, "x") && !level);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LEVEL, 0), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, !pa.writes && !pb.writes);
    uint32_t next = 3;
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LEVEL, ++next), 0);
    CHECK(ctx, level == 4 && next == 4 && !pa.writes && !pb.writes);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LEVEL, 6), 0);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LEVEL, 6), 0);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LABEL, "four"), 0);
    pa.short_write = true;
    CHECK_EQ_INT(ctx, synclink_process(&mgr), SYNCLINK_ERR_TX);
    CHECK(ctx, level == 6 && !strcmp(label, "four") && pa.writes == 1 && pb.writes == 1);
    pa.short_write = false;
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LABEL, "four"), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, pa.writes == 3 && pb.writes == 1);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LABEL, "four"), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, pa.writes == 3 && pb.writes == 1);

    /* 同号不同存储不能推断赋值目标。收窄权限后只改允许发布的变量。 */
    CHECK_EQ_INT(ctx, synclink_manager_deinit(&mgr), 0);
    CHECK_EQ_INT(ctx, synclink_open(&b, separate, capture_write, &pb), 0);
    CHECK_EQ_INT(ctx, synclink_manage(&mgr, peers), 0);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LEVEL, 77), SYNCLINK_ERR_CONFLICT);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, level == 6 && !other && pa.writes == 3 && pb.writes == 1);
    CHECK_EQ_INT(ctx, synclink_manager_deinit(&mgr), 0);
    const uint8_t deny[] = {0};
    synclink_config_t hidden = {SYNCLINK_FIELDS(separate), SYNCLINK_ACCESS(deny)};
    CHECK_EQ_INT(ctx, synclink_init(&b, &hidden), 0);
    CHECK_EQ_INT(ctx, synclink_manage(&mgr, peers), 0);
    CHECK_EQ_INT(ctx, synclink_set(&mgr, LEVEL, 77), 0);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), 0);
    CHECK(ctx, level == 77 && !other && pa.writes == 4 && pb.writes == 1);
    CHECK_EQ_INT(ctx, synclink_manager_deinit(&mgr), 0);
}

typedef struct {
    synclink_manager_t *manager;
    port_t port;
    int detach;
} lifecycle_t;

static void detach_in_callback(void *user, uint8_t id)
{
    (void)id;
    lifecycle_t *state = user;
    state->detach = synclink_manager_deinit(state->manager);
}

static uint32_t lifecycle_clock(void *user)
{
    lifecycle_t *state = user;
    return read_clock(&state->port);
}

static void test_lifecycle(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_PUBLISHER(out, 6);
    SYNCLINK_DEFINE_SUBSCRIBER(in, 6);
    SYNCLINK_DEFINE(other);
    synclink_manager_t mgr = {0}, second = {0};
    synclink_peer_t peers[] = {{.link = &in, .offline_ms = 15}};
    synclink_peer_t conflict[] = {{.link = &other}, {.link = &in}};
    lifecycle_t state = {.manager = &mgr};
    LEVEL_t value = 42, mirror = 0;
    const synclink_field_t tx[] = {SL_BIND(LEVEL, value, SYNCLINK_PUBLISH)};
    const synclink_field_t rx[] = {SL_BIND(LEVEL, mirror, SYNCLINK_SUBSCRIBE)};
    synclink_config_t cfg = {SYNCLINK_FIELDS(rx), .user = &state, .now_ms = lifecycle_clock,
                             .on_update = detach_in_callback};
    CHECK_EQ_INT(ctx, synclink_open(&out, tx, capture_write, &state.port), 0);
    CHECK_EQ_INT(ctx, synclink_init(&in, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_listen(&other, rx), 0);
    CHECK_EQ_INT(ctx, synclink_manage(&mgr, peers), 0);
    CHECK_EQ_INT(ctx, synclink_manage(&mgr, peers), SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, synclink_manage(&second, conflict), SYNCLINK_ERR_DUP_LINK);
    CHECK_EQ_INT(ctx, synclink_listen(&other, rx), 0);
    CHECK_EQ_INT(ctx, synclink_init(&in, &cfg), SYNCLINK_ERR_BUSY);
    CHECK_EQ_INT(ctx, synclink_send_all(&out), 0);
    const packet_t *p = &state.port.sent;
    for (size_t i = 0; i < p->len; ++i) {
        CHECK_EQ_INT(ctx, synclink_feed(&in, p->data + i, 1), 0);
        CHECK(ctx, peers[0].online == (i + 1 == p->len));
    }
    CHECK(ctx, mirror == 42 && state.detach == SYNCLINK_ERR_BUSY && state.port.ticks == 1);
    CHECK_EQ_INT(ctx, synclink_send(&out, LEVEL, 51), 0);
    CHECK_EQ_INT(ctx, synclink_feed(&in, p->data, 4), 0);
    CHECK_EQ_INT(ctx, synclink_manager_deinit(&mgr), 0);
    CHECK_EQ_INT(ctx, synclink_feed(&in, p->data + 4, p->len - 4), 0);
    CHECK(ctx, mirror == 51 && !peers[0].online && state.port.ticks == 1);
    CHECK_EQ_INT(ctx, synclink_process(&mgr), SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_init(&in, &cfg), 0);
    CHECK_EQ_INT(ctx, synclink_manage(&second, conflict), 0);
    CHECK_EQ_INT(ctx, synclink_manager_deinit(&second), 0);
}

int main(void)
{
    test_ctx_t ctx = {0};
    RUN_TEST(&ctx, test_set);
    RUN_TEST(&ctx, test_lifecycle);
    RUN_TEST(&ctx, test_routing);
    RUN_TEST(&ctx, test_mid_write_changes);
    RUN_TEST(&ctx, test_invalid_value);
    RUN_TEST(&ctx, test_timers);
    RUN_TEST(&ctx, test_config);
    printf("TOTAL: %d checks, %d failures\n", ctx.checks, ctx.failures);
    return ctx.failures != 0;
}
