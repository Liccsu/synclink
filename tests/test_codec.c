#include "test_framework.h"
#include "synclink_codec_internal.h"

#define TEST_PAYLOAD 512
#include "synclink_crc.h"
#include <string.h>

typedef struct {
    unsigned count;
    synclink_frame_type_t type;
    size_t len;
    uint8_t body[TEST_PAYLOAD];
} capture_t;

static int capture(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len)
{
    capture_t *c = user;
    c->count++;
    c->type = type;
    c->len = len;
    memcpy(c->body, body, len);
    return SYNCLINK_OK;
}

static void test_crc(test_ctx_t *ctx)
{
    const uint8_t s[] = "123456789";
    CHECK_EQ_INT(ctx, synclink_crc16(s, 9), 0x29B1);
    CHECK_EQ_INT(ctx, synclink_crc16_update(synclink_crc16(s, 3), s + 3, 6), 0x29B1);
    CHECK_EQ_INT(ctx, synclink_crc16(NULL, 0), 0xFFFF);

    uint16_t ref = 0xFFFF;
    uint8_t bytes[256];
    for (unsigned i = 0; i < sizeof(bytes); ++i) {
        bytes[i] = (uint8_t)i;
        ref ^= (uint16_t)(i << 8);
        for (unsigned bit = 0; bit < 8; ++bit) {
            ref = (uint16_t)(((unsigned)ref << 1) ^ ((ref & 0x8000u) ? 0x1021u : 0u));
        }
    }
    CHECK_EQ_INT(ctx, synclink_crc16(bytes, sizeof(bytes)), ref);
}

/* 由独立的 CRC/COBS 实现生成，避免只做自回环。 */
static const uint8_t packet[] = {0, 6, 0x21, 1, 0x54, 0xb8, 0x0b, 1, 3, 0x2e, 0x7a, 0};
static const uint8_t body[] = {1, 0x54, 0xb8, 0x0b, 0, 0};

static void test_wire_vector(test_ctx_t *ctx)
{
    uint8_t out[sizeof(packet)];
    size_t len;
    CHECK_EQ_INT(ctx, synclink_encode_frame(out, sizeof(out), SYNCLINK_FRAME_DATA,
                                            body, sizeof(body), &len), SYNCLINK_OK);
    CHECK_EQ_INT(ctx, len, sizeof(packet));
    CHECK(ctx, memcmp(out, packet, sizeof(packet)) == 0);
    synclink_decoder_t bytes = {0};
    capture_t received = {0};
    for (size_t i = 0; i < sizeof(packet); ++i) {
        CHECK_EQ_INT(ctx, synclink_decoder_feed(&bytes, packet + i, 1, capture, &received), 0);
    }
    CHECK_EQ_INT(ctx, received.count, 1);
    CHECK(ctx, received.len == sizeof(body) && !memcmp(received.body, body, sizeof(body)));
    for (size_t i = 0; i <= sizeof(packet); ++i) {
        synclink_decoder_t dec = {0};
        capture_t c = {0};
        CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, packet, i, capture, &c), SYNCLINK_OK);
        CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, packet + i, sizeof(packet) - i,
                                                capture, &c), SYNCLINK_OK);
        CHECK_EQ_INT(ctx, c.count, 1);
        CHECK_EQ_INT(ctx, c.type, SYNCLINK_FRAME_DATA);
        CHECK_EQ_INT(ctx, c.len, sizeof(body));
        CHECK(ctx, memcmp(c.body, body, sizeof(body)) == 0);
    }
}

static void test_cobs_boundaries(test_ctx_t *ctx)
{
    uint8_t data[TEST_PAYLOAD];
    uint8_t out[SYNCLINK_FRAME_SIZE(sizeof(data))];
    for (size_t n = 0; n <= sizeof(data); ++n) {
        for (unsigned pattern = 0; pattern < 3; ++pattern) {
            for (size_t i = 0; i < n; ++i) {
                data[i] = pattern == 2 ? (uint8_t)i : (uint8_t)pattern;
            }
            uint8_t *p = out + SYNCLINK_BODY_OFFSET(n);
            memcpy(p, data, n);
            size_t len = 0;
            CHECK_EQ_INT(ctx, synclink_encode_frame(out, SYNCLINK_FRAME_SIZE(n),
                                                    SYNCLINK_FRAME_CMD, p, n, &len), SYNCLINK_OK);
            CHECK(ctx, len >= n + 6 && len <= SYNCLINK_FRAME_SIZE(n));
            CHECK(ctx, !memchr(out + 1, 0, len - 2));
            capture_t c = {0};
            synclink_decoder_state_t dec = {0};
            uint8_t buffer[SYNCLINK_FRAME_SIZE(TEST_PAYLOAD) - 2u];
            int rc = 0;
            for (size_t i = 0; i < len; ++i) {
                rc |= sl_decode(&dec, buffer, (uint16_t)n, out + i, 1, capture, &c);
            }
            CHECK_EQ_INT(ctx, rc, SYNCLINK_OK);
            CHECK_EQ_INT(ctx, c.count, 1);
            CHECK_EQ_INT(ctx, c.len, n);
            CHECK(ctx, memcmp(c.body, data, n) == 0);
        }
    }
}

static void test_recovery(test_ctx_t *ctx)
{
    uint8_t stream[2 * sizeof(packet)];
    capture_t c = {0};
    synclink_decoder_t dec = {0};
    memcpy(stream, packet, sizeof(packet));
    memcpy(stream + sizeof(packet), packet, sizeof(packet));
    stream[5] ^= 0x10;
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, stream, sizeof(stream), capture, &c),
                 SYNCLINK_ERR_CRC);
    CHECK_EQ_INT(ctx, c.count, 1);
    stream[1] = 0xff;
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, stream, sizeof(stream), capture, &c),
                 SYNCLINK_ERR_FRAME);
    CHECK_EQ_INT(ctx, c.count, 2);

    const uint8_t bad_type[] = {0,4,0x11,0xe0,0xe3,0};
    const uint8_t too_short[] = {0,1,0};
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, bad_type, sizeof(bad_type), capture, &c),
                 SYNCLINK_ERR_TYPE);
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, too_short, sizeof(too_short), capture, &c),
                 SYNCLINK_ERR_FRAME);
    uint8_t noise[sizeof(dec.buffer) + 1];
    memset(noise, 1, sizeof(noise));
    /* 编码块不超长，但解码出的正文超出 RX 上限。 */
    uint8_t longer[SYNCLINK_FRAME_SIZE(TEST_PAYLOAD) - 1u];
    uint8_t buffer[sizeof(longer) - 1u];
    memset(longer, 1, sizeof(longer));
    longer[sizeof(buffer)] = 0;
    CHECK_EQ_INT(ctx, sl_decode(&dec.state, buffer, TEST_PAYLOAD, longer, sizeof(longer),
                                capture, &c), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, noise, sizeof(noise), capture, &c),
                 SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, synclink_decoder_feed(&dec, packet, sizeof(packet), capture, &c), 0);
    CHECK_EQ_INT(ctx, c.count, 3);
    for (size_t i = 1; i < sizeof(packet) - 1; ++i) {
        synclink_decoder_reset(&dec);
        synclink_decoder_feed(&dec, packet, i, capture, &c);
        synclink_decoder_feed(&dec, packet, sizeof(packet), capture, &c);
        CHECK_EQ_INT(ctx, c.count, i + 3);
    }
}

/* 任意两处分割，三帧共享定界符。中间的坏帧不应影响两侧的正确帧。 */
static void test_split_stream(test_ctx_t *ctx)
{
    enum { stride = sizeof(packet) - 1 };
    uint8_t stream[3 * stride + 1];
    for (size_t i = 0; i < 3; ++i) {
        memcpy(stream + i * stride, packet, sizeof(packet));
    }
    stream[stride + 5] ^= 1;
    for (size_t a = 0; a <= sizeof(stream); ++a) {
        for (size_t b = a; b <= sizeof(stream); ++b) {
            synclink_decoder_t dec = {0};
            capture_t c = {0};
            const size_t offsets[] = {0, a, b, sizeof(stream)};
            unsigned errors = 0;
            for (size_t j = 0; j < 3; ++j) {
                int rc = synclink_decoder_feed(&dec, stream + offsets[j],
                                               offsets[j + 1] - offsets[j], capture, &c);
                CHECK(ctx, !rc || rc == SYNCLINK_ERR_CRC);
                if (rc) ++errors;
            }
            CHECK(ctx, errors == 1 && c.count == 2 && !dec.state.used);
            CHECK(ctx, c.len == sizeof(body) && !memcmp(c.body, body, c.len));
        }
    }
}

static void test_invalid_args(test_ctx_t *ctx)
{
    uint8_t out[12] = {0};
    size_t n;
    CHECK_EQ_INT(ctx, synclink_encode_frame(out, sizeof(out), SYNCLINK_FRAME_DATA, NULL, 1, &n),
                 SYNCLINK_ERR_ARGUMENT);
    CHECK_EQ_INT(ctx, synclink_encode_frame(out, sizeof(out), SYNCLINK_FRAME_DATA, body,
                                            SIZE_MAX, &n), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, synclink_encode_frame(out, sizeof(out) - 1, SYNCLINK_FRAME_DATA, body,
                                            sizeof(body), &n), SYNCLINK_ERR_OVERFLOW);
    CHECK_EQ_INT(ctx, synclink_encode_frame(out, sizeof(out), (synclink_frame_type_t)0x11,
                                            NULL, 0, &n), SYNCLINK_ERR_TYPE);
    CHECK_EQ_INT(ctx, synclink_decoder_feed(NULL, NULL, 0, NULL, NULL), SYNCLINK_ERR_ARGUMENT);
}

void run_codec_tests(test_ctx_t *ctx);
void run_codec_tests(test_ctx_t *ctx)
{
    RUN_TEST(ctx, test_crc);
    RUN_TEST(ctx, test_wire_vector);
    RUN_TEST(ctx, test_cobs_boundaries);
    RUN_TEST(ctx, test_recovery);
    RUN_TEST(ctx, test_split_stream);
    RUN_TEST(ctx, test_invalid_args);
}
