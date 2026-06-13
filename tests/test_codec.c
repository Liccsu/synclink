/**
 * test_codec.c - CRC16 与帧编解码/状态机测试
 */
#include "test_framework.h"
#include "synclink_crc.h"
#include "synclink_codec.h"
#include <string.h>

/* ---- 捕获解析出的帧，供断言 ---- */
typedef struct {
    int      count;
    uint8_t  type;
    uint8_t  seq;
    uint16_t len;
    uint8_t  payload[SYNCLINK_RX_PAYLOAD_SIZE];
} capture_t;

static void on_frame(void *user, synclink_frame_type_t type, uint8_t seq,
                     const uint8_t *payload, uint16_t len)
{
    capture_t *c = (capture_t *)user;
    c->count++;
    c->type = (uint8_t)type;
    c->seq  = seq;
    c->len  = len;
    if (len > 0) {
        memcpy(c->payload, payload, len);
    }
}

static void test_crc_vector(test_ctx_t *ctx)
{
    /* CRC-16/CCITT-FALSE("123456789") == 0x29B1 */
    const uint8_t s[] = "123456789";
    uint16_t crc = synclink_crc16(s, 9);
    CHECK_EQ_INT(ctx, crc, 0x29B1);
}

static void test_encode_decode_roundtrip(test_ctx_t *ctx)
{
    uint8_t frame[64];
    uint8_t payload[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
    capture_t cap;
    synclink_decoder_t dec;
    int n;

    memset(&cap, 0, sizeof(cap));
    synclink_decoder_init(&dec, on_frame, &cap);

    n = synclink_encode_frame(frame, sizeof(frame), SYNCLINK_FRAME_DATA, 7, payload, 4);
    CHECK(ctx, n == (int)(SYNCLINK_FRAME_OVERHEAD + 4));

    synclink_decoder_feed(&dec, frame, (uint16_t)n);
    CHECK_EQ_INT(ctx, cap.count, 1);
    CHECK_EQ_INT(ctx, cap.type, SYNCLINK_FRAME_DATA);
    CHECK_EQ_INT(ctx, cap.seq, 7);
    CHECK_EQ_INT(ctx, cap.len, 4);
    CHECK(ctx, memcmp(cap.payload, payload, 4) == 0);
}

static void test_empty_payload(test_ctx_t *ctx)
{
    uint8_t frame[16];
    capture_t cap;
    synclink_decoder_t dec;
    int n;

    memset(&cap, 0, sizeof(cap));
    synclink_decoder_init(&dec, on_frame, &cap);

    n = synclink_encode_frame(frame, sizeof(frame), SYNCLINK_FRAME_ACK, 0, NULL, 0);
    CHECK_EQ_INT(ctx, n, (int)SYNCLINK_FRAME_OVERHEAD);
    synclink_decoder_feed(&dec, frame, (uint16_t)n);
    CHECK_EQ_INT(ctx, cap.count, 1);
    CHECK_EQ_INT(ctx, cap.len, 0);
}

static void test_bad_crc_rejected(test_ctx_t *ctx)
{
    uint8_t frame[64];
    uint8_t payload[3] = { 1, 2, 3 };
    capture_t cap;
    synclink_decoder_t dec;
    int n;

    memset(&cap, 0, sizeof(cap));
    synclink_decoder_init(&dec, on_frame, &cap);

    n = synclink_encode_frame(frame, sizeof(frame), SYNCLINK_FRAME_DATA, 1, payload, 3);
    frame[6] ^= 0xFF; /* 破坏 payload，CRC 不再匹配 */
    synclink_decoder_feed(&dec, frame, (uint16_t)n);
    CHECK_EQ_INT(ctx, cap.count, 0); /* 坏帧不应回调 */
}

static void test_resync_after_garbage(test_ctx_t *ctx)
{
    uint8_t frame[64];
    uint8_t garbage[5] = { 0x00, 0xAA, 0x11, 0xFF, 0x55 };
    uint8_t payload[2] = { 0x42, 0x43 };
    capture_t cap;
    synclink_decoder_t dec;
    int n;

    memset(&cap, 0, sizeof(cap));
    synclink_decoder_init(&dec, on_frame, &cap);

    /* 先喂垃圾字节，再喂合法帧，应能重同步并解析出 1 帧 */
    synclink_decoder_feed(&dec, garbage, sizeof(garbage));
    n = synclink_encode_frame(frame, sizeof(frame), SYNCLINK_FRAME_DATA, 9, payload, 2);
    synclink_decoder_feed(&dec, frame, (uint16_t)n);
    CHECK_EQ_INT(ctx, cap.count, 1);
    CHECK_EQ_INT(ctx, cap.seq, 9);
    CHECK(ctx, memcmp(cap.payload, payload, 2) == 0);
}

static void test_byte_by_byte(test_ctx_t *ctx)
{
    uint8_t frame[64];
    uint8_t payload[6] = { 1, 2, 3, 4, 5, 6 };
    capture_t cap;
    synclink_decoder_t dec;
    int n, i;

    memset(&cap, 0, sizeof(cap));
    synclink_decoder_init(&dec, on_frame, &cap);

    n = synclink_encode_frame(frame, sizeof(frame), SYNCLINK_FRAME_CMD, 3, payload, 6);
    for (i = 0; i < n; i++) {
        synclink_decoder_feed(&dec, &frame[i], 1); /* 逐字节喂入 */
    }
    CHECK_EQ_INT(ctx, cap.count, 1);
    CHECK_EQ_INT(ctx, cap.type, SYNCLINK_FRAME_CMD);
    CHECK(ctx, memcmp(cap.payload, payload, 6) == 0);
}

static void test_two_frames_back_to_back(test_ctx_t *ctx)
{
    uint8_t buf[128];
    uint8_t p1[1] = { 0xA1 };
    uint8_t p2[2] = { 0xB1, 0xB2 };
    capture_t cap;
    synclink_decoder_t dec;
    int n1, n2;

    memset(&cap, 0, sizeof(cap));
    synclink_decoder_init(&dec, on_frame, &cap);

    n1 = synclink_encode_frame(buf, sizeof(buf), SYNCLINK_FRAME_DATA, 1, p1, 1);
    n2 = synclink_encode_frame(&buf[n1], (uint16_t)(sizeof(buf) - n1),
                               SYNCLINK_FRAME_DATA, 2, p2, 2);
    synclink_decoder_feed(&dec, buf, (uint16_t)(n1 + n2));
    CHECK_EQ_INT(ctx, cap.count, 2); /* 末帧 seq=2 */
    CHECK_EQ_INT(ctx, cap.seq, 2);
}

static void test_encode_overflow(test_ctx_t *ctx)
{
    uint8_t small[4];
    uint8_t payload[10] = {0};
    int n = synclink_encode_frame(small, sizeof(small), SYNCLINK_FRAME_DATA, 0, payload, 10);
    CHECK(ctx, n == SYNCLINK_ERR_OVERFLOW);
}

void run_codec_tests(test_ctx_t *ctx);
void run_codec_tests(test_ctx_t *ctx)
{
    RUN_TEST(ctx, test_crc_vector);
    RUN_TEST(ctx, test_encode_decode_roundtrip);
    RUN_TEST(ctx, test_empty_payload);
    RUN_TEST(ctx, test_bad_crc_rejected);
    RUN_TEST(ctx, test_resync_after_garbage);
    RUN_TEST(ctx, test_byte_by_byte);
    RUN_TEST(ctx, test_two_frames_back_to_back);
    RUN_TEST(ctx, test_encode_overflow);
}

#ifdef CODEC_TEST_STANDALONE
int main(void)
{
    test_ctx_t ctx;
    TEST_BEGIN(&ctx);
    run_codec_tests(&ctx);
    printf("\ncodec: %d checks, %d failures\n", ctx.checks, ctx.failures);
    return ctx.failures == 0 ? 0 : 1;
}
#endif
