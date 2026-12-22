/* 最小回环：一个发布者，一个只读镜像，无需时钟或硬件驱动。 */
#include "synclink.h"
#include <inttypes.h>
#include <stdio.h>

static size_t loopback(void *peer, const uint8_t *data, size_t len)
{
    return synclink_feed(peer, data, len) == SYNCLINK_OK ? len : 0;
}

int main(void)
{
    static synclink_t sender, receiver;
    static uint32_t rpm = 3000, mirror;
    static const synclink_field_t tx[] = {
        SYNCLINK_FIELD(1, SYNCLINK_U32, rpm, SYNCLINK_PUBLISH)
    };
    static const synclink_field_t rx[] = {
        SYNCLINK_FIELD(1, SYNCLINK_U32, mirror, SYNCLINK_SUBSCRIBE)
    };
    synclink_config_t publisher = {
        .fields = tx, .field_count = SYNCLINK_COUNT_OF(tx),
        .write = loopback, .user = &receiver
    };
    synclink_config_t subscriber = {.fields = rx, .field_count = SYNCLINK_COUNT_OF(rx)};

    int rc = synclink_init(&receiver, &subscriber);
    if (!rc) rc = synclink_init(&sender, &publisher);
    if (!rc) rc = synclink_send_all(&sender);
    if (rc) {
        fprintf(stderr, "%s\n", synclink_strerror(rc));
        return 1;
    }
    printf("rpm = %" PRIu32 "\n", mirror);
    return mirror == rpm ? 0 : 1;
}
