/* 一个程序、两条独立字节流。显示端只能看读数，控制端还可以设置阈值。
 * 用两个小队列代替实际驱动，第三个实例模拟外部控制端。 */
#include "synclink_manager.h"
#include "synclink_schema.h"
#include <stdio.h>
#include <string.h>

SL_FIELD(READING, 1, U16);
SL_FIELD(LIMIT, 2, U16);
enum { DISPLAY, CONTROL };

SYNCLINK_DEFINE_PUBLISHER(display, 8);             /* 单向发布，无接收和命令缓冲 */
SYNCLINK_DEFINE_CUSTOM(control, 32, 16, 8, 0, 4); /* 接收命令，不发起命令 */
static READING_t reading;
static LIMIT_t limit = 100;
static const synclink_field_t fields[] = {
    SL_BIND(READING, reading, SYNCLINK_PUBLISH),
    SL_BIND(LIMIT, limit, SYNCLINK_PUBLISH | SYNCLINK_WRITABLE)
};
static const uint8_t display_access[] = {[READING] = SYNCLINK_PUBLISH};
static synclink_peer_t peers[] = {
    [DISPLAY] = {.link = &display},
    [CONTROL] = {.link = &control, .offline_ms = 500}
};
static synclink_manager_t manager;

typedef struct {
    uint8_t bytes[64];
    size_t used;
} queue_t;

static queue_t outputs[2], input;
static uint32_t now;

static size_t enqueue(void *user, const uint8_t *data, size_t len)
{
    queue_t *q = user;
    if (len > sizeof(q->bytes) - q->used) return 0;
    memcpy(q->bytes + q->used, data, len);
    q->used += len;
    return len;
}

static uint32_t now_ms(void *user)
{
    (void)user;
    return now;
}

static int setup(void)
{
    synclink_config_t a = {
        SYNCLINK_FIELDS(fields), SYNCLINK_ACCESS(display_access),
        .write = enqueue, .user = &outputs[DISPLAY]
    };
    synclink_config_t b = {
        SYNCLINK_FIELDS(fields), .write = enqueue, .user = &outputs[CONTROL], .now_ms = now_ms
    };
    int rc = synclink_init(&display, &a);
    if (!rc) rc = synclink_init(&control, &b);
    if (!rc) rc = synclink_manage(&manager, peers);
    return rc;
}

#define TRY(call) do { int rc = (call); if (rc) { \
    fprintf(stderr, "%s: %s\n", #call, synclink_strerror(rc)); return 1; } } while (0)

int main(void)
{
    TRY(setup());
    printf("link RAM: display %zu B, control %zu B\n",
           synclink_ram_size(&display), synclink_ram_size(&control));
    /* 对读数的两次修改合并成一次发布。两条链路均收到最终值。 */
    TRY(synclink_set(&manager, READING, 41));
    TRY(synclink_set(&manager, READING, 42));
    TRY(synclink_process(&manager));
    if (!outputs[DISPLAY].used || outputs[DISPLAY].used != outputs[CONTROL].used) return 1;
    printf("reading %u sent on both links\n", (unsigned)reading);
    outputs[DISPLAY].used = outputs[CONTROL].used = 0;

    /* 独立链路的命令照常直接发送。实际接入时按输入来源调用 synclink_feed。 */
    SYNCLINK_DEFINE_CUSTOM(remote, 0, 5, 8, 1, 0);
    synclink_config_t cfg = {
        .write = enqueue, .user = &input, .now_ms = now_ms, .peer_window = 4,
        .ack_timeout_ms = 50, .max_attempts = 2
    };
    TRY(synclink_init(&remote, &cfg));
    TRY(synclink_send_command(&remote, SL_VALUE(LIMIT, 90), NULL));
    TRY(synclink_feed(&control, input.bytes, input.used));
    TRY(synclink_feed(&remote, outputs[CONTROL].bytes, outputs[CONTROL].used));
    if (limit != 90 || !peers[CONTROL].online || synclink_pending_count(&remote)) return 1;
    outputs[CONTROL].used = 0;

    TRY(synclink_publish(&manager, LIMIT));
    if (outputs[DISPLAY].used || !outputs[CONTROL].used) return 1;
    printf("limit %u sent only to control\n", (unsigned)limit);

    now += 500;
    TRY(synclink_process(&manager));
    if (peers[CONTROL].online) return 1;
    puts("control offline");
    TRY(synclink_manager_deinit(&manager));
    return 0;
}
