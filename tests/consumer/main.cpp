/* 仅使用已安装的公共头文件和 CMake 导出配置。 */
#include <synclink_schema.h>
#include <synclink_batch.h>
#if SYNCLINK_ENABLE_MANAGER
#include <synclink_manager.h>
#endif

SL_FIELD(LEVEL, 7, U32);
SL_STRING(LABEL, 8, 12);

static size_t forward_frame(void *user, const uint8_t *data, size_t len)
{
    auto *receiver = static_cast<synclink_t *>(user);
    return synclink_feed(receiver, data, len) == SYNCLINK_OK ? len : 0;
}

int main()
{
    SYNCLINK_DEFINE_PUBLISHER(sender, 20);
    SYNCLINK_DEFINE_SUBSCRIBER(receiver, 20);
    LEVEL_t value = 0, mirror = 0;
    LABEL_t caption = {}, copy = {};
    const synclink_field_t out[] = {
        SL_BIND(LEVEL, value, SYNCLINK_PUBLISH), SL_BIND(LABEL, caption, SYNCLINK_PUBLISH)
    };
    const synclink_field_t in[] = {
        SL_BIND(LEVEL, mirror, SYNCLINK_SUBSCRIBE), SL_BIND(LABEL, copy, SYNCLINK_SUBSCRIBE)
    };
    if (synclink_listen(&receiver, in) || synclink_open(&sender, out, forward_frame, &receiver))
        return 1;
    if (synclink_send(&sender, LEVEL, 42) || mirror != 42) return 1;
    if (synclink_send(&sender, LABEL, "ok") || copy[1] != 'k') return 1;
    synclink_batch_t batch = SYNCLINK_BATCH(&sender);
    if (synclink_queue(&batch, LEVEL, 7) || synclink_flush(&batch) || mirror != 7) return 1;
#if SYNCLINK_ENABLE_MANAGER
    synclink_manager_t manager{};
    synclink_peer_t peers[1]{};
    peers[0].link = &sender;
    if (synclink_manage(&manager, peers) || synclink_set(&manager, LEVEL, 43) ||
        synclink_process(&manager) || mirror != 43 || synclink_manager_deinit(&manager)) return 1;
#endif
    return 0;
}
