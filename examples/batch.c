/* 一条纯数据链路。每次修改都会更新本地变量，轮末只传最终值。 */
#include "synclink_schema.h"
#include "synclink_batch.h"
#include <stdio.h>

SL_FIELD(LEVEL, 1, U16);
SL_FIELD(ENABLED, 2, BOOL);
SYNCLINK_DEFINE_PUBLISHER(sender, 7);
SYNCLINK_DEFINE_SUBSCRIBER(receiver, 7);
static synclink_batch_t batch = SYNCLINK_BATCH(&sender);
static LEVEL_t level, remote_level;
static ENABLED_t enabled, remote_enabled;
static const synclink_field_t tx[] = {
    SL_BIND(LEVEL, level, SYNCLINK_PUBLISH),
    SL_BIND(ENABLED, enabled, SYNCLINK_PUBLISH)
};
static const synclink_field_t rx[] = {
    SL_BIND(LEVEL, remote_level, SYNCLINK_SUBSCRIBE),
    SL_BIND(ENABLED, remote_enabled, SYNCLINK_SUBSCRIBE)
};

static size_t forward(void *user, const uint8_t *bytes, size_t len)
{
    unsigned *frames = user;
    ++*frames;
    return synclink_feed(&receiver, bytes, len) == SYNCLINK_OK ? len : 0;
}

int main(void)
{
    unsigned frames = 0;
    int rc = synclink_listen(&receiver, rx);
    if (!rc) rc = synclink_open(&sender, tx, forward, &frames);
    if (!rc) rc = synclink_queue(&batch, LEVEL, 41);
    if (!rc) rc = synclink_queue(&batch, LEVEL, 42);
    if (!rc) rc = synclink_queue(&batch, ENABLED, true);
    if (!rc) rc = synclink_flush(&batch);
    if (!rc) rc = synclink_flush(&batch); /* 空批次不会发送心跳。 */
    if (rc) {
        fprintf(stderr, "%s\n", synclink_strerror(rc));
        return 1;
    }
    printf("frames = %u, level = %u, enabled = %d\n", frames, (unsigned)remote_level, remote_enabled);
    return frames != 1 || remote_level != 42 || !remote_enabled;
}
