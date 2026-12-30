#include "synclink_manager.h"
#if SYNCLINK_ENABLE_MANAGER
#include "synclink_batch_internal.h"

static int check_peer(const synclink_peer_t *peer)
{
    if (!sl_ready(peer->link) || (peer->on_state && !peer->offline_ms)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (peer->link->state.route) return SYNCLINK_ERR_DUP_LINK;
    if (sl_busy(peer->link)) return SYNCLINK_ERR_BUSY;
    if (peer->offline_ms > INT32_MAX || peer->heartbeat_ms > INT32_MAX) {
        return SYNCLINK_ERR_RANGE;
    }
    const synclink_binding_t *cfg = &peer->link->state.cfg;
    if ((peer->offline_ms || peer->heartbeat_ms) && !cfg->now_ms) {
        return SYNCLINK_ERR_CLOCK;
    }
    if (peer->offline_ms && !peer->link->storage->rx_size) {
        return SYNCLINK_ERR_DISABLED;
    }
    return peer->heartbeat_ms && !cfg->write ? SYNCLINK_ERR_ARGUMENT : SYNCLINK_OK;
}

static int receive(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len);

int synclink_manager_init(synclink_manager_t *manager, synclink_peer_t *peers, size_t count)
{
    if (!manager || !peers || !count) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (manager->peers || manager->busy) return SYNCLINK_ERR_BUSY;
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
    /* 全部校验成功才登记。先完成所有绑定，再调用用户提供的时钟。 */
    *manager = (synclink_manager_t){.peers = peers, .count = count, .busy = true};
    for (size_t i = 0; i < count; ++i) {
        synclink_peer_t *peer = &peers[i];
        peer->route = (synclink_route_t){peer->offline_ms ? receive : NULL, peer};
        peer->link->state.route = &peer->route;
        peer->status = SYNCLINK_OK;
        peer->online = false;
        peer->changes = (synclink_changes_t){0};
        peer->last_rx_ms = 0;
        peer->last_heartbeat_ms = 0;
    }
    for (size_t i = 0; i < count; ++i) {
        synclink_peer_t *peer = &peers[i];
        if (peer->heartbeat_ms) {
            const synclink_binding_t *cfg = &peer->link->state.cfg;
            peer->last_heartbeat_ms = cfg->now_ms(cfg->user);
        }
    }
    manager->busy = false;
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
        const synclink_binding_t *cfg = &peer->link->state.cfg;
        peer->last_rx_ms = cfg->now_ms(cfg->user);
        set_online(peer, true);
    }
    return rc;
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

int synclink_manager_deinit(synclink_manager_t *manager)
{
    if (!valid(manager)) return SYNCLINK_ERR_ARGUMENT;
    if (manager->busy) return SYNCLINK_ERR_BUSY;
    for (size_t i = 0; i < manager->count; ++i) {
        synclink_peer_t *p = &manager->peers[i];
        if (!p->link || p->link->state.route != &p->route) return SYNCLINK_ERR_ARGUMENT;
        if (sl_busy(p->link)) return SYNCLINK_ERR_BUSY;
    }
    for (size_t i = 0; i < manager->count; ++i) {
        synclink_peer_t *p = &manager->peers[i];
        p->link->state.route = NULL;
        p->online = false;
        p->changes = (synclink_changes_t){0};
    }
    *manager = (synclink_manager_t){0};
    return SYNCLINK_OK;
}

int synclink_set_value(synclink_manager_t *manager, synclink_value_t value)
{
    if (!valid(manager)) return SYNCLINK_ERR_ARGUMENT;
    const synclink_field_t *target = NULL;
    size_t capacity = SIZE_MAX;
    for (size_t i = 0; i < manager->count; ++i) {
        const synclink_t *link = manager->peers[i].link;
        const synclink_field_t *field = sl_find(link, value.id, 0);
        if (!field || !(sl_access(&link->state.cfg, field) & SYNCLINK_PUBLISH)) continue;
        if (target && (field->ptr != target->ptr || field->size != target->size ||
                       field->type != target->type)) {
            return SYNCLINK_ERR_CONFLICT;
        }
        target = field;
        if (link->storage->tx_size < capacity) capacity = link->storage->tx_size;
    }
    if (!target) return SYNCLINK_ERR_NOT_FOUND;
    bool changed;
    int len = sl_assign(target, capacity, &value, &changed);
    if (len < 0) return len;
    if (!changed) return SYNCLINK_OK;
    return synclink_mark_changed(manager, value.id);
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
            sl_mark(&peer->changes, id);
            rc = SYNCLINK_OK;
        }
    }
    return rc;
}

static int publish_one(synclink_peer_t *peer, uint8_t id)
{
    bool marked = sl_bit(peer->changes.dirty, id);
    peer->changes.dirty[id >> 3] &= (uint8_t)~(1u << (id & 7));
    int rc = synclink_send_field(peer->link, id);
    if (marked && rc) {
        sl_set(peer->changes.dirty, id);
    }
    if (marked) {
        sl_refresh_pending(&peer->changes);
    }
    return rc;
}

static int process_peer(synclink_peer_t *peer)
{
    synclink_t *sl = peer->link;
    const synclink_binding_t *cfg = &sl->state.cfg;
    int rc = synclink_poll(sl);
    if (rc == SYNCLINK_ERR_BUSY) {
        return rc;
    }
    if (peer->changes.pending) {
        rc = sl_first_error(rc, sl_publish_set(peer->link, &peer->changes, false));
    }
    if (!peer->heartbeat_ms && !peer->online) {
        return rc;
    }
    if (!cfg->now_ms) {
        return sl_first_error(rc, SYNCLINK_ERR_CLOCK);
    }
    uint32_t now = cfg->now_ms(cfg->user);
    if (peer->online && (uint32_t)(now - peer->last_rx_ms) >= peer->offline_ms) {
        set_online(peer, false);
    }
    if (peer->heartbeat_ms && (uint32_t)(now - peer->last_heartbeat_ms) >= peer->heartbeat_ms) {
        peer->last_heartbeat_ms = now;
        rc = sl_first_error(rc, synclink_heartbeat(sl));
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
            peer->status = sl_publish_set(peer->link, &peer->changes, true);
        } else if (can_publish(peer->link, id)) {
            peer->status = publish_one(peer, id);
            found = true;
        } else {
            peer->status = SYNCLINK_OK;
        }
        result = sl_first_error(result, peer->status);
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
#endif /* SYNCLINK_ENABLE_MANAGER */
