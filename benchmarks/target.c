/* 单链路测量入口。对不同版本使用同一份应用、字段和回调。
 * 各步骤保留独立符号，便于在模拟器中记录指令数和最低栈指针。 */
#include "synclink.h"
#include <string.h>

SYNCLINK_DEFINE_CUSTOM(channel, 192, 192, 64, 4, 16);
static uint32_t values[32];
static uint8_t wire[256], received[256];
static size_t length;

#define FIELD(i) SYNCLINK_FIELD(i + 1, SYNCLINK_U32, values[i], \
    SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE | SYNCLINK_WRITABLE)
static const synclink_field_t fields[] = {
    FIELD(0), FIELD(1), FIELD(2), FIELD(3), FIELD(4), FIELD(5), FIELD(6), FIELD(7),
    FIELD(8), FIELD(9), FIELD(10), FIELD(11), FIELD(12), FIELD(13), FIELD(14), FIELD(15),
    FIELD(16), FIELD(17), FIELD(18), FIELD(19), FIELD(20), FIELD(21), FIELD(22), FIELD(23),
    FIELD(24), FIELD(25), FIELD(26), FIELD(27), FIELD(28), FIELD(29), FIELD(30), FIELD(31)
};

static uint32_t now(void *user)
{
    (void)user;
    return 1;
}

static size_t output(void *user, const uint8_t *data, size_t size)
{
    (void)user;
    if (size > sizeof(wire)) return 0;
    memcpy(wire, data, size);
    length = size;
    return size;
}

int setup(void)
{
    for (unsigned i = 0; i < 32; ++i) values[i] = i * 12345u + 5000u;
    synclink_config_t cfg = {SYNCLINK_FIELDS(fields), .write = output, .now_ms = now};
    return synclink_init(&channel, &cfg);
}

int single(void)
{
#ifdef BENCH_ASSIGN
    return synclink_send_value(&channel, synclink_u32(1, 5000));
#else
    return synclink_send_field(&channel, 1);
#endif
}
int batch(void) { return synclink_send_all(&channel); }
int command(void) { return synclink_send_command(&channel, synclink_u32(1, 500), NULL); }

int copy(void)
{
    memcpy(received, wire, length);
    return 0;
}

int feed(void)
{
#ifdef BENCH_BYTEWISE
    for (size_t i = 0; i < length; ++i) {
        if (synclink_feed(&channel, received + i, 1)) return 1;
    }
    return 0;
#else
    return synclink_feed(&channel, received, length);
#endif
}

int verify(void)
{
    return synclink_pending_count(&channel) != 0 || values[0] != 500;
}

int main(void)
{
    return setup() || single() || copy() || feed() || batch() || copy() || feed() ||
           command() || copy() || feed() || copy() || feed() || verify();
}
