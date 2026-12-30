/* libFuzzer：随机分片、损坏帧和重新封装的任意正文均进入实际接收路径。 */
#include "synclink.h"
#include <stdlib.h>
#include <string.h>

#define FUZZ_PAYLOAD 512

typedef struct {
    uint8_t flag;
    int32_t number;
    char str[8];
    uint8_t bytes[4];
    unsigned updates;
    unsigned writes;
} state_t;

static size_t sink(void *user, const uint8_t *data, size_t len)
{
    state_t *state = user;
    if (len < 6 || data[0] || data[len - 1] || memchr(data + 1, 0, len - 2)) {
        abort();
    }
    ++state->writes;
    return len;
}

static void updated(void *user, uint8_t id)
{
    (void)id;
    ++((state_t *)user)->updates;
}

static int feed(state_t *state, const uint8_t *data, size_t size, size_t chunk)
{
    const unsigned access = SYNCLINK_SUBSCRIBE | SYNCLINK_WRITABLE;
    const synclink_field_t fields[] = {
        SYNCLINK_FIELD(0, SYNCLINK_BOOL, state->flag, access),
        SYNCLINK_FIELD(1, SYNCLINK_I32, state->number, access),
        SYNCLINK_FIELD(2, SYNCLINK_STRING, state->str, access),
        SYNCLINK_FIELD(3, SYNCLINK_BYTES, state->bytes, access)
    };
    synclink_config_t cfg = {.write = sink, .user = state, .on_update = updated,
                             .fields = fields, .field_count = SYNCLINK_COUNT_OF(fields)};
    SYNCLINK_DEFINE_CUSTOM(short_rx, 0, 16, 8, 0, 1);
    SYNCLINK_DEFINE_SIZED(long_rx, 16, FUZZ_PAYLOAD);
    synclink_t *sl = size && (data[size / 2] & 1u) ? &short_rx : &long_rx;
    if (synclink_init(sl, &cfg)) abort();
    int result = 0;
    while (size) {
        size_t n = size < chunk ? size : chunk;
        int rc = synclink_feed(sl, data, n);
        if (!result) result = rc;
        size -= n;
        data += n;
    }
    if (state->flag > 1 || !memchr(state->str, 0, sizeof(state->str))) abort();
    return result;
}

static void check_chunks(const uint8_t *data, size_t size, size_t chunk)
{
    state_t a = {0}, b = {0};
    int one = feed(&a, data, size, size);
    int many = feed(&b, data, size, chunk);
    if (one != many || a.flag != b.flag || a.number != b.number || a.updates != b.updates ||
        a.writes != b.writes || memcmp(a.str, b.str, sizeof(a.str)) ||
        memcmp(a.bytes, b.bytes, sizeof(a.bytes))) {
        abort();
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (!size) return 0;
    size_t chunk = 1u + (data[0] & 15u);
    check_chunks(data, size, chunk);
    if (size <= FUZZ_PAYLOAD) {
        uint8_t frame[SYNCLINK_FRAME_SIZE(FUZZ_PAYLOAD)];
        size_t len;
        for (int t = SYNCLINK_FRAME_DATA; t <= SYNCLINK_FRAME_ACK; ++t) {
            if (synclink_encode_frame(frame, sizeof(frame), (synclink_frame_type_t)t,
                                      data, size, &len)) abort();
            check_chunks(frame, len, chunk);
        }
    }
    return 0;
}
