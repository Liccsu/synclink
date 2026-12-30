/* 从独立的 C++ 工程使用已安装的 C 库。 */
#include <synclink_manager.h>
#include <cstdint>

static size_t forward_frame(void *user, const uint8_t *data, size_t len)
{
    auto *receiver = static_cast<synclink_t *>(user);
    return synclink_feed(receiver, data, len) == SYNCLINK_OK ? len : 0;
}

int main()
{
    SYNCLINK_DEFINE_SIZED(sender, 64, 32);
    SYNCLINK_DEFINE_DATA(receiver, 0, 6);
    uint32_t value = 42, mirror = 0;
    const synclink_field_t out = SYNCLINK_FIELD(7, SYNCLINK_U32, value, SYNCLINK_PUBLISH);
    const synclink_field_t in = SYNCLINK_FIELD(7, SYNCLINK_U32, mirror, SYNCLINK_SUBSCRIBE);
    synclink_config_t tx{}, rx{};
    tx.write = forward_frame;
    tx.user = &receiver;
    tx.fields = &out;
    tx.field_count = 1;
    rx.fields = &in;
    rx.field_count = 1;
    if (synclink_init(&sender, &tx) || synclink_init(&receiver, &rx)) return 1;

    synclink_manager_t manager{};
    synclink_peer_t peer{};
    peer.link = &sender;
    return synclink_manager_init(&manager, &peer, 1) ||
           synclink_publish(&manager, 7) || mirror != value;
}
