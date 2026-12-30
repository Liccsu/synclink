/* 一个发布端和一个接收端，直接回环。C99 可用，无需时钟或管理层。 */
#include "synclink_schema.h"
#include <inttypes.h>
#include <stdio.h>

SL_FIELD(LEVEL, 1, U32);

SYNCLINK_DEFINE_PUBLISHER(sender, 6);
SYNCLINK_DEFINE_SUBSCRIBER(receiver, 6);
static LEVEL_t value, mirror;
static const synclink_field_t tx[] = {SL_BIND(LEVEL, value, SYNCLINK_PUBLISH)};
static const synclink_field_t rx[] = {SL_BIND(LEVEL, mirror, SYNCLINK_SUBSCRIBE)};

static size_t loopback(void *peer, const uint8_t *data, size_t len)
{
    return synclink_feed(peer, data, len) == SYNCLINK_OK ? len : 0;
}

int main(void)
{
    int rc = synclink_listen(&receiver, rx);
    if (!rc) rc = synclink_open(&sender, tx, loopback, &receiver);
    if (!rc) rc = synclink_send(&sender, LEVEL, 3000);
    if (rc) {
        fprintf(stderr, "%s\n", synclink_strerror(rc));
        return 1;
    }
    printf("value = %" PRIu32 "\n", mirror);
    return mirror == 3000 ? 0 : 1;
}
