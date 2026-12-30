#include "synclink_manager.h"
#include "synclink_internal.h"

static int first_error(int current, int next)
{
    return current == SYNCLINK_OK ? next : current;
}

static int check_peer(const synclink_peer_t *peer)
{
    if (!sl_ready(peer->link) || (peer->on_state && !peer->offline_ms)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (peer->offline_ms > INT32_MAX || peer->heartbeat_ms > INT32_MAX) {
        return SYNCLINK_ERR_RANGE;
    }
    const synclink_config_t *cfg = &peer->link->state.cfg;
    if ((peer->offline_ms || peer->heartbeat_ms) && !cfg->now_ms) {
        return SYNCLINK_ERR_CLOCK;
    }
    if (peer->offline_ms && !peer->link->storage->rx_size) {
        return SYNCLINK_ERR_DISABLED;
    }
    return peer->heartbeat_ms && !cfg->write ? SYNCLINK_ERR_ARGUMENT : SYNCLINK_OK;
}

int synclink_manager_init(synclink_manager_t *manager, synclink_peer_t *peers, size_t count)
{
    if (!manager || !peers || !count) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    for (size_t i = 0; i < count; ++i) {
        int rc = check_peer(&peers[i]);
        if (rc) {
            return rc;
        }
        for (size_t j = 0; j < i; ++j) {
            if (peers[i].link->storage == peers[j].link->storage) {
                return SYNCLINK_ERR_DUP_LINK;
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        synclink_peer_t *peer = &peers[i];
        const synclink_config_t *cfg = &peer->link->state.cfg;
        peer->status = SYNCLINK_OK;
        peer->online = false;
        peer->pending = false;
        memset(peer->dirty, 0, sizeof(peer->dirty));
        peer->last_rx_ms = 0;
        peer->last_heartbeat_ms = peer->heartbeat_ms ? cfg->now_ms(cfg->user) : 0;
    }
    *manager = (synclink_manager_t){.peers = peers, .count = count};
    return SYNCLINK_OK;
}

static void set_online(synclink_peer_t *peer, bool online)
{
    if (peer->online != online) {
        peer->online = online;
        if (peer->on_state) {
            peer->on_state(peer->link->state.cfg.user, online);
        }
    }
}

/* 在完整帧分发处计时，避免把噪声、半帧当心跳，也不会漏掉一批坏帧中的好帧。 */
static int receive(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len)
{
    synclink_peer_t *peer = user;
    int rc = sl_dispatch(peer->link, type, body, len);
    if (rc == SYNCLINK_OK || rc == SYNCLINK_ERR_TX) {
        const synclink_config_t *cfg = &peer->link->state.cfg;
        peer->last_rx_ms = cfg->now_ms(cfg->user);
        set_online(peer, true);
    }
    return rc;
}

int synclink_peer_feed(synclink_peer_t *peer, const uint8_t *data, size_t len)
{
    if (!peer || !sl_ready(peer->link)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (!peer->offline_ms) {
        return synclink_feed(peer->link, data, len);
    }
    if (!peer->link->state.cfg.now_ms) {
        return SYNCLINK_ERR_CLOCK;
    }
    return sl_feed(peer->link, data, len, receive, peer);
}

static bool can_publish(const synclink_t *sl, uint8_t id)
{
    const synclink_field_t *field = sl_find(sl, id, 0);
    return field && (sl_access(&sl->state.cfg, field) & SYNCLINK_PUBLISH);
}

static bool valid(const synclink_manager_t *manager)
{
    return manager && manager->peers && manager->count;
}

int synclink_mark_changed(synclink_manager_t *manager, uint8_t id)
{
    if (!valid(manager)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    int rc = SYNCLINK_ERR_NOT_FOUND;
    for (size_t i = 0; i < manager->count; ++i) {
        synclink_peer_t *peer = &manager->peers[i];
        if (can_publish(peer->link, id)) {
            sl_set(peer->dirty, id);
            peer->pending = true;
            rc = SYNCLINK_OK;
        }
    }
    return rc;
}

/* 在 write 回调之前摘掉本帧已有的标记。回调中再次标记同一字段会留给下一轮。
 * 短写只恢复本帧，不重发已被其它链路或之前的帧接收的值。 */
static int emit(synclink_peer_t *peer, const uint8_t marked[32], size_t used)
{
    if (!peer->pending) {
        return sl_send_data(peer->link, used);
    }
    for (size_t i = 0; i < sizeof(peer->dirty); ++i) {
        peer->dirty[i] &= (uint8_t)~marked[i];
    }
    int rc = sl_send_data(peer->link, used);
    if (rc) {
        for (size_t i = 0; i < sizeof(peer->dirty); ++i) {
            peer->dirty[i] |= marked[i];
        }
    }
    return rc;
}

static void refresh_pending(synclink_peer_t *peer)
{
    peer->pending = false;
    for (size_t i = 0; i < sizeof(peer->dirty); ++i) {
        if (peer->dirty[i]) {
            peer->pending = true;
            break;
        }
    }
}

static int publish_set(synclink_peer_t *peer, bool all)
{
    synclink_t *sl = peer->link;
    const synclink_config_t *cfg = &sl->state.cfg;
    size_t capacity = sl->storage->tx_size;
    if (!capacity) {
        return SYNCLINK_OK;
    }
    if (sl->state.sending) {
        return SYNCLINK_ERR_BUSY;
    }
    uint8_t *body = sl->storage->tx + sl->storage->tx_offset;
    uint8_t marked[32] = {0};
    size_t used = 0;
    int result = SYNCLINK_OK;
    for (size_t i = 0; i < cfg->field_count; ++i) {
        const synclink_field_t *field = &cfg->fields[i];
        if (!(sl_access(cfg, field) & SYNCLINK_PUBLISH) ||
            (!all && !sl_bit(peer->dirty, field->id))) {
            continue;
        }
        int n = sl_append(body + used, capacity - used, field);
        if (n == SYNCLINK_ERR_OVERFLOW && used) {
            int rc = emit(peer, marked, used);
            if (rc) {
                return first_error(result, rc);
            }
            used = 0;
            memset(marked, 0, sizeof(marked));
            n = sl_append(body, capacity, field);
        }
        if (n < 0) {
            /* 一个过长或暂时无效的值不能让同一路的其它字段一直发不出去。 */
            result = first_error(result, n);
            continue;
        }
        if (sl_bit(peer->dirty, field->id)) {
            sl_set(marked, field->id);
        }
        used += (size_t)n;
    }
    if (used) {
        result = first_error(result, emit(peer, marked, used));
    }
    if (peer->pending) {
        refresh_pending(peer);
    }
    return result;
}

static int publish_one(synclink_peer_t *peer, uint8_t id)
{
    bool marked = sl_bit(peer->dirty, id);
    peer->dirty[id >> 3] &= (uint8_t)~(1u << (id & 7));
    int rc = synclink_send_field(peer->link, id);
    if (marked && rc) {
        sl_set(peer->dirty, id);
    }
    if (marked) {
        refresh_pending(peer);
    }
    return rc;
}

static int process_peer(synclink_peer_t *peer)
{
    synclink_t *sl = peer->link;
    const synclink_config_t *cfg = &sl->state.cfg;
    int rc = synclink_poll(sl);
    if (rc == SYNCLINK_ERR_BUSY) {
        return rc;
    }
    if (peer->pending) {
        rc = first_error(rc, publish_set(peer, false));
    }
    if (!peer->heartbeat_ms && !peer->online) {
        return rc;
    }
    if (!cfg->now_ms) {
        return first_error(rc, SYNCLINK_ERR_CLOCK);
    }
    uint32_t now = cfg->now_ms(cfg->user);
    if (peer->online && (uint32_t)(now - peer->last_rx_ms) >= peer->offline_ms) {
        set_online(peer, false);
    }
    if (peer->heartbeat_ms && (uint32_t)(now - peer->last_heartbeat_ms) >= peer->heartbeat_ms) {
        peer->last_heartbeat_ms = now;
        rc = first_error(rc, synclink_heartbeat(sl));
    }
    return rc;
}

typedef enum { PUBLISH_ONE, PUBLISH_ALL, PROCESS } operation_t;

static int visit(synclink_manager_t *manager, operation_t op, uint8_t id)
{
    if (!valid(manager)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (manager->busy) {
        return SYNCLINK_ERR_BUSY;
    }
    manager->busy = true;
    bool found = op != PUBLISH_ONE;
    int result = SYNCLINK_OK;
    for (size_t i = 0; i < manager->count; ++i) {
        synclink_peer_t *peer = &manager->peers[i];
        if (op == PROCESS) {
            peer->status = process_peer(peer);
        } else if (op == PUBLISH_ALL) {
            peer->status = publish_set(peer, true);
        } else if (can_publish(peer->link, id)) {
            peer->status = publish_one(peer, id);
            found = true;
        } else {
            peer->status = SYNCLINK_OK;
        }
        result = first_error(result, peer->status);
    }
    manager->busy = false;
    return found ? result : SYNCLINK_ERR_NOT_FOUND;
}

int synclink_publish(synclink_manager_t *manager, uint8_t id)
{
    return visit(manager, PUBLISH_ONE, id);
}

int synclink_publish_all(synclink_manager_t *manager)
{
    return visit(manager, PUBLISH_ALL, 0);
}

int synclink_process(synclink_manager_t *manager)
{
    return visit(manager, PROCESS, 0);
}
