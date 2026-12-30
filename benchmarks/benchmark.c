/* 主机微基准。发送回调复制一次，不包含实际传输等待时间。 */
#include "synclink.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PAYLOAD 192
static uint8_t frame[SYNCLINK_FRAME_SIZE(PAYLOAD)];
static size_t frame_len;

static size_t write_frame(void *user, const uint8_t *data, size_t len)
{
    (void)user;
    memcpy(frame, data, len);
    frame_len = len;
    return len;
}

static void run(size_t count)
{
    SYNCLINK_DEFINE_DATA(a, PAYLOAD, 0);
    SYNCLINK_DEFINE_DATA(b, 0, PAYLOAD);
    uint32_t source[32], mirror[32] = {0};
    synclink_field_t tx[32], rx[32];
    for (size_t i = 0; i < count; ++i) {
        source[i] = (uint32_t)i * 12345u + 5000u;
        tx[i] = (synclink_field_t)SYNCLINK_FIELD((uint8_t)(i + 1), SYNCLINK_U32,
                                                 source[i], SYNCLINK_PUBLISH);
        rx[i] = (synclink_field_t)SYNCLINK_FIELD((uint8_t)(i + 1), SYNCLINK_U32,
                                                 mirror[i], SYNCLINK_SUBSCRIBE);
    }
    synclink_config_t ca = {.write = write_frame, .fields = tx, .field_count = count};
    synclink_config_t cb = {.fields = rx, .field_count = count};
    if (synclink_init(&a, &ca) || synclink_init(&b, &cb) || synclink_send_all(&a) ||
        synclink_feed(&b, frame, frame_len) || memcmp(source, mirror, count * sizeof(*source))) {
        fputs("benchmark requires sufficient RX and TX capacity\n", stderr);
        exit(EXIT_FAILURE);
    }

    size_t n = 2000000u / count;
    double scale = 1.0e9 / CLOCKS_PER_SEC / (double)n;
    clock_t start = clock();
    for (size_t i = 0; i < n; ++i) {
        synclink_send_all(&a);
    }
    clock_t sent = clock();
    for (size_t i = 0; i < n; ++i) {
        synclink_feed(&b, frame, frame_len);
    }
    clock_t received = clock();
    for (size_t i = 0; i < n / 4; ++i) {
        for (size_t j = 0; j < frame_len; ++j) {
            synclink_feed(&b, frame + j, 1);
        }
    }
    clock_t end = clock();
    printf("%2zu fields (%3zu bytes): tx %.1f ns  rx %.1f ns  byte-rx %.1f ns\n",
           count, frame_len, (double)(sent - start) * scale, (double)(received - sent) * scale,
           (double)(end - received) * scale * 4);
}

int main(void)
{
    SYNCLINK_DEFINE(normal);
    SYNCLINK_DEFINE_DATA(data, 64, 64);
    printf("default %zu bytes, data(64,64) %zu bytes, field %zu bytes\n",
           synclink_ram_size(&normal), synclink_ram_size(&data), sizeof(synclink_field_t));
    run(1);
    run(8);
    run(32);
    return 0;
}
