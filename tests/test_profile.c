/* 同一份测试在资源裁剪、最大缓冲和用户指定的配置下运行。 */
#include "test_framework.h"
#include "synclink.h"
#include <string.h>

#define MAX_SIZE(a, b) ((a) > (b) ? (a) : (b))
#define MAX_BODY MAX_SIZE(SYNCLINK_CMD_BODY_SIZE, SYNCLINK_TX_PAYLOAD_SIZE)

static uint8_t frame[SYNCLINK_FRAME_SIZE(MAX_BODY)];
static size_t sent;
static uint32_t now;
static int outcome;
static unsigned frames;

static size_t write_frame(void *user, const uint8_t *data, size_t len)
{
    (void)user;
    if (len > sizeof(frame)) return 0;
    memcpy(frame, data, len);
    sent = len;
    return len;
}

static uint32_t clock_ms(void *user)
{
    (void)user;
    return now;
}

static void on_result(void *user, uint32_t request, uint8_t id, int status)
{
    (void)user; (void)request; (void)id;
    outcome = status;
}

static int check_body(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len)
{
    test_ctx_t *ctx = user;
    ++frames;
    CHECK_EQ_INT(ctx, type, SYNCLINK_FRAME_DATA);
    CHECK_EQ_INT(ctx, len, SYNCLINK_RX_PAYLOAD_SIZE);
    for (size_t i = 0; i < len; ++i) {
        if (body[i] != 0xff) {
            CHECK(ctx, body[i] == 0xff);
            break;
        }
    }
    return SYNCLINK_OK;
}

static void test_frame_limit(test_ctx_t *ctx)
{
    static synclink_decoder_t dec;
    static uint8_t large[SYNCLINK_FRAME_SIZE(SYNCLINK_RX_PAYLOAD_SIZE)];
    uint8_t *body = large + SYNCLINK_BODY_OFFSET(SYNCLINK_RX_PAYLOAD_SIZE);
    memset(body, 0xff, SYNCLINK_RX_PAYLOAD_SIZE);
    size_t n = 0;
    CHECK_EQ_INT(ctx, synclink_encode_frame(large, sizeof(large), SYNCLINK_FRAME_DATA, body,
                                            SYNCLINK_RX_PAYLOAD_SIZE, &n), 0);
    CHECK(ctx, n <= sizeof(large));
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, large, n / 2, check_body, ctx), 0);
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, large + n / 2, n - n / 2, check_body, ctx), 0);
    CHECK_EQ_INT(ctx, frames, 1);
}

/* SMALL 的一个命令槽只受发送开关控制，与默认实例的槽数无关。 */
static void test_small_commands(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE_SMALL(small);
    synclink_config_t cfg = {.write = write_frame, .now_ms = clock_ms, .send_commands = true};
#if SYNCLINK_ENABLE_CMD_TX
    CHECK_EQ_INT(ctx, synclink_init(&small, &cfg), SYNCLINK_OK);
    CHECK_EQ_INT(ctx, synclink_send_command(&small, synclink_u8(1, 42), NULL), SYNCLINK_OK);
    CHECK_EQ_INT(ctx, synclink_pending_count(&small), 1);
    CHECK_EQ_INT(ctx, synclink_send_command(&small, synclink_u8(1, 43), NULL), SYNCLINK_ERR_FULL);
#else
    CHECK_EQ_INT(ctx, synclink_init(&small, &cfg), SYNCLINK_ERR_DISABLED);
#endif
}

static void test_selected_profile(test_ctx_t *ctx)
{
    SYNCLINK_DEFINE(sl);
    printf("link RAM: %zu bytes (including buffers)\n", synclink_ram_size(&sl));
    char value[SYNCLINK_MAX_VALUE_SIZE + 1];
    memset(value, 'x', sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
    synclink_field_t field = SYNCLINK_FIELD(0, SYNCLINK_STRING, value,
                                              SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE);
    synclink_config_t cfg = {.write = write_frame, .now_ms = clock_ms, .fields = &field,
                             .field_count = 1, .on_result = SYNCLINK_MAX_PENDING ? on_result : NULL};
#if SYNCLINK_TX_PAYLOAD_SIZE < 2 || SYNCLINK_RX_PAYLOAD_SIZE < 2
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), SYNCLINK_ERR_OVERFLOW);
    return;
#endif
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), 0);
    size_t size = SYNCLINK_MAX_VALUE_SIZE + (SYNCLINK_MAX_VALUE_SIZE >= 15 ? 3u : 2u);
    int expected = size <= SYNCLINK_TX_PAYLOAD_SIZE ? 0 : SYNCLINK_ERR_OVERFLOW;
    CHECK_EQ_INT(ctx, synclink_send_all(&sl), expected);
    CHECK_EQ_INT(ctx, synclink_send_field(&sl, 0), expected);
    if (!expected && size <= SYNCLINK_RX_PAYLOAD_SIZE) {
        value[0] = '\0';
        CHECK_EQ_INT(ctx, synclink_feed(&sl, frame, sent), 0);
        CHECK_EQ_INT(ctx, strlen(value), SYNCLINK_MAX_VALUE_SIZE);
    }
    field.access = SYNCLINK_WRITABLE;
#if SYNCLINK_ENABLE_CMD_RX && SYNCLINK_RX_PAYLOAD_SIZE >= 6
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), 0);
#else
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg),
                 SYNCLINK_ENABLE_CMD_RX ? SYNCLINK_ERR_OVERFLOW : SYNCLINK_ERR_DISABLED);
    field.access = SYNCLINK_PUBLISH;
    CHECK_EQ_INT(ctx, synclink_init(&sl, &cfg), 0);
#endif
#if SYNCLINK_MAX_PENDING
    CHECK_EQ_INT(ctx, synclink_send_command(&sl, synclink_string(0, value), NULL), 0);
    CHECK_EQ_INT(ctx, synclink_pending_count(&sl), 1);
    for (unsigned i = 0; i <= (unsigned)SYNCLINK_CMD_MAX_RETRIES; ++i) {
        now += SYNCLINK_CMD_ACK_TIMEOUT_MS;
        CHECK_EQ_INT(ctx, synclink_poll(&sl), 0);
    }
    CHECK_EQ_INT(ctx, outcome, SYNCLINK_ERR_TIMEOUT);
    CHECK_EQ_INT(ctx, synclink_pending_count(&sl), 0);
#if SYNCLINK_ENABLE_CMD_RX
    if (size + 4 <= SYNCLINK_RX_PAYLOAD_SIZE) {
        /* 用独立缓冲保存请求，写 ACK 时不会修改 feed 的输入。 */
        uint8_t request[SYNCLINK_FRAME_SIZE(SYNCLINK_CMD_BODY_SIZE)];
        CHECK_EQ_INT(ctx, synclink_send_command(&sl, synclink_string(0, value), NULL), 0);
        memcpy(request, frame, sent);
        value[0] = '\0';
        CHECK_EQ_INT(ctx, synclink_feed(&sl, request, sent), 0);
        CHECK_EQ_INT(ctx, strlen(value), SYNCLINK_MAX_VALUE_SIZE);
        CHECK_EQ_INT(ctx, synclink_feed(&sl, frame, sent), 0);
        CHECK_EQ_INT(ctx, synclink_pending_count(&sl), 0);
        CHECK_EQ_INT(ctx, outcome, SYNCLINK_OK);
    }
#endif
    /* 数值命令的缓存不能因为字符串配置较小而溢出。 */
    CHECK_EQ_INT(ctx, synclink_send_command(&sl, synclink_u64(0, UINT64_MAX), NULL), 0);
#else
    CHECK_EQ_INT(ctx, synclink_send_command(&sl, synclink_u32(0, 1), NULL), SYNCLINK_ERR_DISABLED);
    CHECK_EQ_INT(ctx, synclink_poll(&sl), 0);
    CHECK_EQ_INT(ctx, synclink_pending_count(&sl), 0);
#if SYNCLINK_RX_PAYLOAD_SIZE >= 7
    const uint8_t cmd[] = {1,0,0,0,0,0xc1,'a'};
    uint8_t input[SYNCLINK_FRAME_SIZE(sizeof(cmd))];
    size_t len = 0;
    CHECK_EQ_INT(ctx, synclink_encode_frame(input, sizeof(input), SYNCLINK_FRAME_CMD,
                                            cmd, sizeof(cmd), &len), 0);
#if SYNCLINK_ENABLE_CMD_RX
    CHECK_EQ_INT(ctx, synclink_feed(&sl, input, len), 0);
    CHECK(ctx, !strcmp(value, "a"));
#else
    CHECK_EQ_INT(ctx, synclink_feed(&sl, input, len), SYNCLINK_ERR_DISABLED);
#endif
#endif
#endif
}

int main(void)
{
    test_ctx_t ctx = {0};
    RUN_TEST(&ctx, test_frame_limit);
    RUN_TEST(&ctx, test_selected_profile);
    RUN_TEST(&ctx, test_small_commands);
    return ctx.failures != 0;
}
