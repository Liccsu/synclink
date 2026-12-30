/* libFuzzer：把不同容量、权限和短写时序下的实际收发与逐字段参考模型比较。 */
#include "synclink_manager.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    synclink_t *remote;
    unsigned writes, fail_at;
    uint8_t allowed, queued, received;
    uint8_t mirror[8];
} path_t;

static void observed(void *user, uint8_t id)
{
    path_t *p = user;
    if (id >= 8 || (p->received & (1u << id))) abort();
    p->received |= (uint8_t)(1u << id);
}

static size_t send(void *user, const uint8_t *data, size_t len)
{
    path_t *p = user;
    if (++p->writes == p->fail_at) return 0;
    if (synclink_feed(p->remote, data, len)) abort();
    return len;
}

/* 本测试的所有值都为 U8，所以每帧可容纳的字段数是已知常数。 */
static bool verify(path_t *p, const uint8_t *values, uint8_t selected, unsigned per_frame)
{
    unsigned fields = 0, frames = 0;
    bool failed = false;
    uint8_t accepted = 0;
    for (unsigned i = 0; i < 8; ++i) {
        uint8_t mask = (uint8_t)(1u << i);
        if (!(selected & p->allowed & mask)) continue;
        if (fields++ % per_frame == 0 && ++frames == p->fail_at) {
            failed = true;
            break;
        }
        if (p->mirror[i] != values[i]) abort();
        accepted |= mask;
    }
    if (frames != p->writes || accepted != p->received) abort();
    p->queued &= (uint8_t)~accepted;
    return failed;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2) return 0;
    SYNCLINK_DEFINE_DATA(a, 3, 0);
    SYNCLINK_DEFINE_DATA(b, 9, 0);
    SYNCLINK_DEFINE_DATA(c, 0, 3);
    SYNCLINK_DEFINE_DATA(d, 0, 9);
    synclink_peer_t peers[] = {{.link = &a}, {.link = &b}};
    path_t paths[] = {{.remote = &c, .allowed = data[0]}, {.remote = &d, .allowed = data[1]}};
    synclink_manager_t manager = {0};
    uint8_t values[8] = {0}, access[2][8];
    synclink_field_t tx[8], rx[2][8];
    for (uint8_t id = 0; id < 8; ++id) {
        tx[id] = (synclink_field_t)SYNCLINK_FIELD(id, SYNCLINK_U8, values[id], SYNCLINK_PUBLISH);
    }
    for (size_t j = 0; j < 2; ++j) {
        path_t *p = &paths[j];
        for (uint8_t id = 0; id < 8; ++id) {
            access[j][id] = (p->allowed & (1u << id)) ? SYNCLINK_PUBLISH : 0;
            rx[j][id] = (synclink_field_t)SYNCLINK_FIELD(id, SYNCLINK_U8, p->mirror[id],
                                                         SYNCLINK_SUBSCRIBE);
        }
        synclink_config_t out = {SYNCLINK_FIELDS(tx), SYNCLINK_ACCESS(access[j]),
                                 .write = send, .user = p};
        synclink_config_t in = {SYNCLINK_FIELDS(rx[j]), .on_update = observed, .user = p};
        if (synclink_init(peers[j].link, &out) || synclink_init(p->remote, &in)) abort();
    }
    if (synclink_manager_init(&manager, peers, 2)) abort();

    /* 位 0..2 选择字段，3..4 选择操作，5..7 控制短写。最后无故障排空一次。 */
    for (size_t i = 2; i <= size; ++i) {
        unsigned byte = i < size ? data[i] : 0x18u;
        uint8_t id = (uint8_t)(byte & 7u);
        uint8_t bit = (uint8_t)(1u << id);
        unsigned op = (byte >> 3) & 3u;
        bool found = ((paths[0].allowed | paths[1].allowed) & bit) != 0;
        if (!op) {
            int rc;
            if (byte & 32u) {
                uint8_t next = (uint8_t)(values[id] + 1u);
                rc = synclink_set_value(&manager, synclink_u8(id, next));
                if (found && values[id] != next) abort();
            } else {
                ++values[id];
                rc = synclink_mark_changed(&manager, id);
            }
            if (rc != (found ? SYNCLINK_OK : SYNCLINK_ERR_NOT_FOUND)) abort();
            for (size_t j = 0; j < 2; ++j) paths[j].queued |= paths[j].allowed & bit;
            continue;
        }
        for (size_t j = 0; j < 2; ++j) {
            paths[j].writes = paths[j].received = 0;
            paths[j].fail_at = ((byte >> 7) == j) ? (byte >> 5) & 3u : 0;
        }
        int rc = op == 1 ? synclink_publish(&manager, id) :
                 op == 2 ? synclink_publish_all(&manager) : synclink_process(&manager);
        int expected = op == 1 && !found ? SYNCLINK_ERR_NOT_FOUND : SYNCLINK_OK;
        for (size_t j = 0; j < 2; ++j) {
            path_t *p = &paths[j];
            uint8_t selected = op == 1 ? bit : op == 2 ? UINT8_MAX : p->queued;
            bool failed = verify(p, values, selected, j ? 3u : 1u);
            if (failed) expected = SYNCLINK_ERR_TX;
            if (peers[j].status != (failed ? SYNCLINK_ERR_TX : SYNCLINK_OK)) abort();
        }
        if (rc != expected) abort();
    }
    if (paths[0].queued || paths[1].queued) abort();
    if (synclink_manager_deinit(&manager)) abort();
    return 0;
}
