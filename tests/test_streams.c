/* Linux 主机联调。两条独立的系统字节流，一条单向发布，一条同时接收命令。
 * 编译、运行方式见 docs/performance.md。测试不访问真实设备。 */
#define _DEFAULT_SOURCE
#include "synclink_schema.h"
#include "synclink_manager.h"
#include <pty.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#define REQUIRE(test) do {                                                      \
    if (!(test)) {                                                              \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test);              \
        exit(EXIT_FAILURE);                                                     \
    }                                                                           \
} while (0)

SL_FIELD(LEVEL, 1, U32);
SL_FIELD(LIMIT, 2, U16);
SYNCLINK_DEFINE_PUBLISHER(first, 6);
SYNCLINK_DEFINE_SMALL(second);
SYNCLINK_DEFINE_SUBSCRIBER(remote_a, 6);
SYNCLINK_DEFINE_CUSTOM(remote_b, 0, 8, 8, 1, 0);

typedef struct {
    int fd;
    size_t queued;
    bool drop_next;
    unsigned sent;
} channel_t;

static uint32_t instant;
static unsigned applications, results;

static uint32_t now_ms(void *user)
{
    (void)user;
    return instant;
}

static size_t output(void *user, const uint8_t *bytes, size_t len)
{
    channel_t *ch = user;
    ++ch->sent;
    if (ch->drop_next) {
        ch->drop_next = false;
        return len;
    }
    /* 每条链路本轮最多交给内核一帧，上一帧须已排空。 */
    REQUIRE(!ch->queued);
    REQUIRE(write(ch->fd, bytes, len) == (ssize_t)len);
    ch->queued = len;
    return len;
}

static void drain(channel_t *src, int reader, synclink_t *link, size_t chunk)
{
    uint8_t data[16];
    REQUIRE(src->queued && chunk && chunk <= sizeof(data));
    while (src->queued) {
        size_t want = src->queued < chunk ? src->queued : chunk;
        ssize_t n = read(reader, data, want);
        REQUIRE(n > 0);
        REQUIRE(!synclink_feed(link, data, (size_t)n));
        src->queued -= (size_t)n;
    }
}

static void on_update(void *user, uint8_t id)
{
    (void)user;
    REQUIRE(id == LIMIT);
    ++applications;
}

static void on_result(void *user, uint32_t request, uint8_t id, int status)
{
    (void)user;
    ++results;
    REQUIRE(request == results && id == LIMIT && status == SYNCLINK_OK);
}

int main(void)
{
    int tx, rx, sockets[2];
    struct termios mode;
    alarm(30); /* 传输异常时不让阻塞读永久挂起。 */
    REQUIRE(openpty(&tx, &rx, NULL, NULL, NULL) == 0);
    REQUIRE(tcgetattr(rx, &mode) == 0);
    cfmakeraw(&mode);
    REQUIRE(tcsetattr(rx, TCSANOW, &mode) == 0);
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);

    channel_t a = {.fd = tx}, b = {.fd = sockets[0]}, reverse = {.fd = sockets[1]};
    LEVEL_t level = 0, left = 0, right = 0;
    LIMIT_t limit = 0;
    const synclink_field_t local[] = {
        SL_BIND(LEVEL, level, SYNCLINK_PUBLISH),
        SL_BIND(LIMIT, limit, SYNCLINK_WRITABLE)
    };
    const synclink_field_t fields_a[] = {SL_BIND(LEVEL, left, SYNCLINK_SUBSCRIBE)};
    const synclink_field_t fields_b[] = {SL_BIND(LEVEL, right, SYNCLINK_SUBSCRIBE)};
    const uint8_t rights[] = {[LEVEL] = SYNCLINK_PUBLISH};
    synclink_config_t one = {
        SYNCLINK_FIELDS(local), SYNCLINK_ACCESS(rights), .write = output, .user = &a
    };
    synclink_config_t two = {
        SYNCLINK_FIELDS(local), .write = output, .user = &b, .now_ms = now_ms, .on_update = on_update
    };
    synclink_config_t client = {
        SYNCLINK_FIELDS(fields_b), .write = output, .user = &reverse, .now_ms = now_ms,
        .ack_timeout_ms = 3, .max_attempts = 2, .peer_window = 4, .on_result = on_result
    };
    synclink_manager_t manager = {0};
    synclink_peer_t peers[] = {{.link = &first}, {.link = &second, .offline_ms = 50}};
    REQUIRE(!synclink_init(&first, &one));
    REQUIRE(!synclink_init(&second, &two));
    REQUIRE(!synclink_listen(&remote_a, fields_a));
    REQUIRE(!synclink_init(&remote_b, &client));
    REQUIRE(!synclink_manage(&manager, peers));

    for (uint32_t i = 1; i <= 10000; ++i) {
        uint32_t value = i * UINT32_C(0x1234567);
        REQUIRE(!synclink_set(&manager, LEVEL, value - 1u));
        REQUIRE(!synclink_set(&manager, LEVEL, value));
        REQUIRE(!synclink_process(&manager));
        drain(&a, rx, &remote_a, 1 + i % 6);
        drain(&b, sockets[1], &remote_b, 1 + i % 12);
        REQUIRE(left == value && right == value);
        if (i % 100) continue;

        /* 丢掉首次 ACK。再投递重传帧，验证变量只被写入一次。 */
        const uint16_t next = (uint16_t)(i / 100);
        b.drop_next = true;
        REQUIRE(!synclink_send_command(&remote_b, SL_VALUE(LIMIT, next), NULL));
        drain(&reverse, sockets[0], &second, 1);
        REQUIRE(applications == next && peers[1].online && !b.queued);
        instant += 3;
        REQUIRE(!synclink_poll(&remote_b));
        drain(&reverse, sockets[0], &second, 7);
        drain(&b, sockets[1], &remote_b, 2);
        REQUIRE(limit == next && applications == next && results == next);
        REQUIRE(!synclink_pending_count(&remote_b));
    }
    REQUIRE(a.sent == 10000 && b.sent == 10200 && reverse.sent == 200);
    instant += 50;
    REQUIRE(!synclink_process(&manager) && !peers[1].online);
    REQUIRE(!synclink_manager_deinit(&manager));
    close(tx);
    close(rx);
    close(sockets[0]);
    close(sockets[1]);
    puts("Two streams: 20000 DATA frames, 100 lost ACKs, 100 applications, 100 results");
    return 0;
}
