#include "synclink_batch_internal.h"

static int queue(synclink_batch_t *batch, uint8_t id, const synclink_value_t *value)
{
    if (!batch || !sl_ready(batch->link)) return SYNCLINK_ERR_ARGUMENT;
    const synclink_t *sl = batch->link;
    const synclink_field_t *field = sl_find(sl, id, 0);
    if (!field) return SYNCLINK_ERR_NOT_FOUND;
    if (!(sl_access(&sl->state.cfg, field) & SYNCLINK_PUBLISH)) return SYNCLINK_ERR_ACCESS;
    if (value) {
        bool changed;
        int len = sl_assign(field, sl->storage->tx_size, value, &changed);
        if (len < 0) return len;
        if (!changed) return SYNCLINK_OK;
    }
    sl_mark(&batch->changes, id);
    return SYNCLINK_OK;
}

int synclink_queue_value(synclink_batch_t *batch, synclink_value_t value)
{
    return queue(batch, value.id, &value);
}

int synclink_queue_field(synclink_batch_t *batch, uint8_t id)
{
    return queue(batch, id, NULL);
}

/* 在 write 回调之前摘掉本帧已有的标记。回调中再次标记同一字段会留给下一轮。
 * 短写只恢复本帧，不重发已被其它链路或之前的帧接收的值。 */
static int emit(synclink_t *sl, synclink_changes_t *changes, const uint8_t marked[32], size_t used)
{
    if (!changes->pending) {
        return sl_send_data(sl, used);
    }
    for (size_t i = 0; i < sizeof(changes->dirty); ++i) {
        changes->dirty[i] &= (uint8_t)~marked[i];
    }
    int rc = sl_send_data(sl, used);
    if (rc) {
        for (size_t i = 0; i < sizeof(changes->dirty); ++i) {
            changes->dirty[i] |= marked[i];
        }
    }
    return rc;
}

void sl_refresh_pending(synclink_changes_t *changes)
{
    changes->pending = false;
    for (size_t i = 0; i < sizeof(changes->dirty); ++i) {
        if (changes->dirty[i]) {
            changes->pending = true;
            break;
        }
    }
}

int sl_publish_set(synclink_t *sl, synclink_changes_t *changes, bool all)
{
    const synclink_binding_t *cfg = &sl->state.cfg;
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
            (!all && !sl_bit(changes->dirty, field->id))) {
            continue;
        }
        int n = sl_append(body + used, capacity - used, field);
        if (n == SYNCLINK_ERR_OVERFLOW && used) {
            int rc = emit(sl, changes, marked, used);
            if (rc) {
                return sl_first_error(result, rc);
            }
            used = 0;
            memset(marked, 0, sizeof(marked));
            n = sl_append(body, capacity, field);
        }
        if (n < 0) {
            /* 一个过长或暂时无效的值不能让同一路的其它字段一直发不出去。 */
            result = sl_first_error(result, n);
            continue;
        }
        if (sl_bit(changes->dirty, field->id)) {
            sl_set(marked, field->id);
        }
        used += (size_t)n;
    }
    if (used) {
        result = sl_first_error(result, emit(sl, changes, marked, used));
    }
    if (changes->pending) {
        sl_refresh_pending(changes);
    }
    return result;
}

int synclink_flush(synclink_batch_t *batch)
{
    if (!batch || !sl_ready(batch->link)) return SYNCLINK_ERR_ARGUMENT;
    if (!batch->changes.pending) return SYNCLINK_OK;
    return sl_publish_set(batch->link, &batch->changes, false);
}
