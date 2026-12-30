#include "synclink_internal.h"
#include <float.h>

/* 变长类型与不支持的本机类型均返回 0。 */
uint8_t sl_width(synclink_dtype_t type)
{
    static const uint8_t sizes[] = {
        0, 1, 1, 2, 2, 4, 4, 8, 8,
        sizeof(float) == 4 && FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128 ? 4 : 0,
        sizeof(double) == 8 && FLT_RADIX == 2 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024 ? 8 : 0,
        1
    };
    return (unsigned)type < SYNCLINK_COUNT_OF(sizes) ? sizes[type] : 0;
}

/* ID 占用标记只在校验期间使用，不在实例中常驻 256 项索引。 */
static bool seen(uint8_t bits[32], uint8_t id)
{
    uint8_t mask = (uint8_t)(1u << (id & 7));
    uint8_t *slot = &bits[id >> 3];
    if (*slot & mask) {
        return true;
    }
    *slot |= mask;
    return false;
}

static int check_field(const synclink_storage_t *storage, const synclink_config_t *cfg,
                       const synclink_field_t *f)
{
    if (!f->ptr || !f->access ||
        (f->access & ~(SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE | SYNCLINK_WRITABLE))) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    uint8_t access = sl_access(cfg, f);
    if (access & ~f->access) {
        return SYNCLINK_ERR_ACCESS;
    }
    if (((access & SYNCLINK_PUBLISH) && !storage->tx_size) ||
        ((access & SYNCLINK_SUBSCRIBE) && !storage->rx_size) ||
        ((access & SYNCLINK_WRITABLE) && !storage->window)) {
        return SYNCLINK_ERR_DISABLED;
    }
    if (!cfg->write && (access & (SYNCLINK_PUBLISH | SYNCLINK_WRITABLE))) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (f->type == SYNCLINK_STRING || f->type == SYNCLINK_BYTES) {
        /* 共用表中没有开放给本链路的字段，不占用它的值容量。 */
        size_t max = access ? storage->value_size : 255u;
        max += (f->type == SYNCLINK_STRING);
        return (f->size && f->size <= max) ? SYNCLINK_OK : SYNCLINK_ERR_RANGE;
    }
    uint8_t width = sl_width((synclink_dtype_t)f->type);
    return width && f->size == width ? SYNCLINK_OK : SYNCLINK_ERR_TYPE;
}

int synclink_init(synclink_t *sl, const synclink_config_t *cfg)
{
    if (!sl || !sl->storage || !cfg || cfg->field_count > 256 ||
        (cfg->field_count && !cfg->fields) || cfg->access_count > 256 ||
        (!!cfg->access != !!cfg->access_count)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (sl->state.decoder.active || sl->state.polling || sl->state.sending) {
        return SYNCLINK_ERR_BUSY;
    }
    const synclink_storage_t *storage = sl->storage;
    uint8_t peer_window = cfg->peer_window ? cfg->peer_window :
                          (storage->window ? storage->window : SYNCLINK_CMD_WINDOW);
    if (cfg->ack_timeout_ms > INT32_MAX || cfg->max_attempts > 256 ||
        storage->slots > peer_window) {
        return SYNCLINK_ERR_RANGE;
    }
    uint8_t ids[32] = {0};
    for (size_t i = 0; i < cfg->field_count; ++i) {
        const synclink_field_t *f = &cfg->fields[i];
        if (seen(ids, f->id)) {
            return SYNCLINK_ERR_DUP_ID;
        }
        int rc = check_field(storage, cfg, f);
        if (rc != SYNCLINK_OK) {
            return rc;
        }
    }
    for (size_t i = 0; i < cfg->access_count; ++i) {
        if (cfg->access[i] && !sl_bit(ids, (uint8_t)i)) {
            return SYNCLINK_ERR_NOT_FOUND;
        }
    }

    /* 所有检查通过后再替换旧配置。重置会话不会清空业务变量。 */
    sl->state.cfg = *cfg;
    sl->state.cfg.peer_window = peer_window;
    if (!cfg->ack_timeout_ms) {
        sl->state.cfg.ack_timeout_ms = SYNCLINK_CMD_ACK_TIMEOUT_MS;
    }
    if (!cfg->max_attempts) {
        sl->state.cfg.max_attempts = 1u + SYNCLINK_CMD_MAX_RETRIES;
    }
    sl->state.decoder = (synclink_decoder_state_t){0};
#if SYNCLINK_ENABLE_CMD_TX
    sl->state.next_request = cfg->first_request ? cfg->first_request : 1;
    sl->state.pending_count = 0;
    for (size_t i = 0; i < storage->slots; ++i) {
        storage->pending[i].request = 0;
    }
#endif
#if SYNCLINK_ENABLE_CMD_RX
    sl->state.newest = 0;
    sl->state.history_head = 0;
    if (storage->window) {
        memset(storage->history, 0, storage->window * sizeof(storage->history[0]));
    }
#endif
    sl->state.initialized = true;
    return SYNCLINK_OK;
}

/* 同序表走 hint，连续 ID 按偏移查找。稀疏乱序表仍可直接使用。 */
const synclink_field_t *sl_find(const synclink_t *sl, uint8_t id, size_t hint)
{
    const synclink_field_t *table = sl->state.cfg.fields;
    size_t n = sl->state.cfg.field_count;
    if (!n) {
        return NULL;
    }
    if (hint < n && table[hint].id == id) {
        return &table[hint];
    }
    size_t offset = (uint8_t)(id - table[0].id);
    if (offset < n && table[offset].id == id) {
        return &table[offset];
    }
    for (size_t i = 0; i < n; ++i) {
        if (table[i].id == id) {
            return &table[i];
        }
    }
    return NULL;
}

/* 标量在主机序和小端线序之间转换。两方向操作相同，不做未对齐的类型解引用。 */
void sl_copy_value(void *dst, const sl_tlv_t *tlv)
{
    const uint16_t one = 1;
    if (*(const unsigned char *)&one || tlv->type >= SYNCLINK_STRING) {
        if (tlv->len) {
            memcpy(dst, tlv->data, tlv->len);
        }
    } else {
        uint8_t *bytes = dst;
        for (size_t i = 0; i < tlv->len; ++i) {
            bytes[i] = tlv->data[tlv->len - 1u - i];
        }
    }
}

void sl_write_tlv(uint8_t *out, const sl_tlv_t *tlv)
{
    *out++ = tlv->id;
    *out++ = (uint8_t)((tlv->type << 4) | (tlv->len < 15 ? tlv->len : 15));
    if (tlv->len >= 15) {
        *out++ = tlv->len;
    }
    sl_copy_value(out, tlv);
}

int sl_read_tlv(sl_tlv_t *tlv, const uint8_t *body, size_t remaining)
{
    if (remaining < 2) {
        return SYNCLINK_ERR_FRAME;
    }
    tlv->id = body[0];
    tlv->type = body[1] >> 4;
    tlv->len = body[1] & 15u;
    if (tlv->len == 15) {
        if (remaining < 3 || body[2] < 15) {
            return SYNCLINK_ERR_FRAME;
        }
        tlv->len = body[2];
    }
    size_t size = sl_tlv_size(tlv->len);
    if (size > remaining) {
        return SYNCLINK_ERR_FRAME;
    }
    tlv->data = body + (size - tlv->len);
    return (int)size;
}

int sl_validate(const synclink_field_t *field, const sl_tlv_t *tlv)
{
    if (field->type != tlv->type) {
        return SYNCLINK_ERR_TYPE;
    }
    if (tlv->type == SYNCLINK_STRING) {
        if (tlv->len >= field->size || memchr(tlv->data, 0, tlv->len)) {
            return SYNCLINK_ERR_RANGE;
        }
    } else if (tlv->len != field->size) {
        return SYNCLINK_ERR_TYPE;
    } else if (tlv->type == SYNCLINK_BOOL && tlv->data[0] > 1) {
        return SYNCLINK_ERR_RANGE;
    }
    return SYNCLINK_OK;
}

static void sl_store(const synclink_field_t *field, const sl_tlv_t *tlv)
{
    sl_copy_value(field->ptr, tlv);
    if (field->type == SYNCLINK_STRING) {
        ((char *)field->ptr)[tlv->len] = '\0';
    }
}

void sl_apply(synclink_t *sl, const synclink_field_t *field, const sl_tlv_t *tlv)
{
    sl_store(field, tlv);
    if (sl->state.cfg.on_update) {
        sl->state.cfg.on_update(sl->state.cfg.user, field->id);
    }
}

int sl_write(synclink_t *sl, const uint8_t *frame, size_t len)
{
    if (!sl->state.cfg.write) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (sl->state.sending) {
        return SYNCLINK_ERR_BUSY;
    }
    sl->state.sending = true;
    size_t sent = sl->state.cfg.write(sl->state.cfg.user, frame, len);
    sl->state.sending = false;
    return sent == len ? SYNCLINK_OK : SYNCLINK_ERR_TX;
}

int sl_append(uint8_t *out, size_t available, const synclink_field_t *f)
{
    sl_tlv_t tlv = {f->ptr, f->id, f->type, (uint8_t)f->size};
    if (f->type == SYNCLINK_STRING) {
        const uint8_t *end = memchr(f->ptr, 0, f->size);
        if (!end) {
            return SYNCLINK_ERR_RANGE;
        }
        tlv.len = (uint8_t)(end - tlv.data);
    } else if (f->type == SYNCLINK_BOOL && tlv.data[0] > 1) {
        return SYNCLINK_ERR_RANGE;
    }
    size_t size = sl_tlv_size(tlv.len);
    if (size > available) {
        return SYNCLINK_ERR_OVERFLOW;
    }
    sl_write_tlv(out, &tlv);
    return (int)size;
}

/* DATA 直接在本链路的发送区构造，不把随容量增长的临时数组放到栈上。 */
int sl_send_data(synclink_t *sl, size_t used)
{
    const synclink_storage_t *s = sl->storage;
    size_t len;
    int rc = synclink_encode_frame(s->tx, (size_t)s->tx_size + s->tx_offset + 3u,
                                   SYNCLINK_FRAME_DATA, s->tx + s->tx_offset,
                                   used, &len);
    return rc == SYNCLINK_OK ? sl_write(sl, s->tx, len) : rc;
}

int synclink_heartbeat(synclink_t *sl)
{
    if (!sl_ready(sl)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    uint8_t frame[SYNCLINK_FRAME_SIZE(0)];
    size_t len;
    int rc = synclink_encode_frame(frame, sizeof(frame), SYNCLINK_FRAME_DATA, NULL, 0, &len);
    return rc == SYNCLINK_OK ? sl_write(sl, frame, len) : rc;
}

static int send_batch(synclink_t *sl, const uint8_t *ids, size_t count, uint8_t *bits)
{
    const synclink_storage_t *s = sl->storage;
    const synclink_config_t *cfg = &sl->state.cfg;
    if (sl->state.sending) {
        return SYNCLINK_ERR_BUSY;
    }
    if (!s->tx_size) {
        return SYNCLINK_ERR_DISABLED;
    }
    uint8_t *body = s->tx + s->tx_offset;
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        const synclink_field_t *f;
        if (ids) {
            if (bits && seen(bits, ids[i])) {
                return SYNCLINK_ERR_DUP_ID;
            }
            f = sl_find(sl, ids[i], i);
            if (!f) {
                return SYNCLINK_ERR_NOT_FOUND;
            }
            if (!(sl_access(cfg, f) & SYNCLINK_PUBLISH)) {
                return SYNCLINK_ERR_ACCESS;
            }
        } else {
            f = &cfg->fields[i];
            if (!(sl_access(cfg, f) & SYNCLINK_PUBLISH)) {
                continue;
            }
        }
        int n = sl_append(body + used, s->tx_size - used, f);
        if (n < 0) {
            return n;
        }
        used += (size_t)n;
    }
    return sl_send_data(sl, used);
}

int synclink_send_field(synclink_t *sl, uint8_t id)
{
    return sl_ready(sl) ? send_batch(sl, &id, 1, NULL) : SYNCLINK_ERR_ARGUMENT;
}

int synclink_send_fields(synclink_t *sl, const uint8_t *ids, size_t count)
{
    if (!sl_ready(sl) || !ids || !count || count > 256) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    uint8_t bits[32] = {0};
    return send_batch(sl, ids, count, bits);
}

int synclink_send_all(synclink_t *sl)
{
    return sl_ready(sl) ? send_batch(sl, NULL, sl->state.cfg.field_count, NULL) : SYNCLINK_ERR_ARGUMENT;
}

/* 先校验整帧再写回。顺序与字段表相同的前缀天然没有重复 ID。
 * 首次遇到乱序或额外字段时才为该前缀补建位图。 */
static int handle_data(synclink_t *sl, const uint8_t *body, size_t len)
{
    const synclink_config_t *cfg = &sl->state.cfg;
    uint8_t bits[32];
    bool ordered = true;
    size_t count = 0;
    for (size_t pos = 0; pos < len; ) {
        sl_tlv_t tlv;
        int n = sl_read_tlv(&tlv, body + pos, len - pos);
        if (n < 0) {
            return n;
        }
        const synclink_field_t *f;
        if (ordered && count < cfg->field_count && cfg->fields[count].id == tlv.id) {
            f = &cfg->fields[count];
        } else {
            if (ordered) {
                memset(bits, 0, sizeof(bits));
                for (size_t i = 0; i < count; ++i) {
                    sl_set(bits, cfg->fields[i].id);
                }
                ordered = false;
            }
            if (seen(bits, tlv.id)) {
                return SYNCLINK_ERR_DUP_ID;
            }
            f = sl_find(sl, tlv.id, count);
        }
        if (f && (sl_access(cfg, f) & SYNCLINK_SUBSCRIBE)) {
            int rc = sl_validate(f, &tlv);
            if (rc != SYNCLINK_OK) {
                return rc;
            }
            if ((size_t)n == len) {
                sl_apply(sl, f, &tlv);
                return SYNCLINK_OK;
            }
        }
        ++count;
        pos += (size_t)n;
    }
    if (count < 2) {
        return SYNCLINK_OK;
    }

    /* 此后正文一直保存在本实例的接收缓冲中，写回期间不调用用户代码。 */
    for (size_t i = 0; i < count; ++i) {
        sl_tlv_t tlv;
        int n = sl_read_tlv(&tlv, body, len);
        if (n < 0) {
            return n;
        }
        const synclink_field_t *f = ordered ? &cfg->fields[i] : sl_find(sl, tlv.id, i);
        if (f && (sl_access(cfg, f) & SYNCLINK_SUBSCRIBE)) {
            sl_store(f, &tlv);
        }
        body += n;
        len -= (size_t)n;
    }
    if (cfg->on_update) {
        size_t limit = ordered ? count : cfg->field_count;
        for (size_t i = 0; i < limit; ++i) {
            const synclink_field_t *f = &cfg->fields[i];
            if ((ordered || sl_bit(bits, f->id)) && (sl_access(cfg, f) & SYNCLINK_SUBSCRIBE)) {
                cfg->on_update(cfg->user, f->id);
            }
        }
    }
    return SYNCLINK_OK;
}

int sl_dispatch(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len)
{
    synclink_t *sl = user;
    switch (type) {
    case SYNCLINK_FRAME_DATA: return handle_data(sl, body, len);
#if SYNCLINK_ENABLE_CMD_RX
    case SYNCLINK_FRAME_CMD:
        return sl->storage->window ? sl_handle_cmd(sl, body, len) : SYNCLINK_ERR_DISABLED;
#endif
#if SYNCLINK_ENABLE_CMD_TX
    case SYNCLINK_FRAME_ACK:
        return sl->storage->slots ? sl_handle_ack(sl, body, len) : SYNCLINK_ERR_DISABLED;
#endif
    default: return SYNCLINK_ERR_DISABLED;
    }
}

int synclink_feed(synclink_t *sl, const uint8_t *data, size_t len)
{
    return sl_feed(sl, data, len, sl_dispatch, sl);
}

void synclink_reset_rx(synclink_t *sl)
{
    if (sl_ready(sl) && !sl->state.decoder.active) {
        sl->state.decoder = (synclink_decoder_state_t){0};
    }
}
