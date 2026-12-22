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

static int check_field(const synclink_field_t *f)
{
    if (!f->ptr || !f->access ||
        (f->access & ~(SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE | SYNCLINK_WRITABLE))) {
        return SYNCLINK_ERR_ARGUMENT;
    }
#if !SYNCLINK_ENABLE_CMD_RX
    if (f->access & SYNCLINK_WRITABLE) {
        return SYNCLINK_ERR_DISABLED;
    }
#endif
    if (f->type == SYNCLINK_STRING || f->type == SYNCLINK_BYTES) {
        size_t max = SYNCLINK_MAX_VALUE_SIZE + (f->type == SYNCLINK_STRING);
        return (f->size && f->size <= max) ? SYNCLINK_OK : SYNCLINK_ERR_RANGE;
    }
    uint8_t width = sl_width((synclink_dtype_t)f->type);
    return width && f->size == width ? SYNCLINK_OK : SYNCLINK_ERR_TYPE;
}

int synclink_init(synclink_t *sl, const synclink_config_t *cfg)
{
    if (!sl || !cfg || cfg->field_count > 256 || (cfg->field_count && !cfg->fields)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    uint8_t ids[32] = {0};
    for (size_t i = 0; i < cfg->field_count; ++i) {
        const synclink_field_t *f = &cfg->fields[i];
        if (seen(ids, f->id)) {
            return SYNCLINK_ERR_DUP_ID;
        }
        if (!cfg->write && (f->access & (SYNCLINK_PUBLISH | SYNCLINK_WRITABLE))) {
            return SYNCLINK_ERR_ARGUMENT;
        }
        int rc = check_field(f);
        if (rc != SYNCLINK_OK) {
            return rc;
        }
    }
    sl->cfg = *cfg;
    synclink_decoder_reset(&sl->decoder);
#if SYNCLINK_MAX_PENDING
    sl->next_request = cfg->first_request ? cfg->first_request : 1;
    sl->pending_count = 0;
    sl->polling = false;
    for (size_t i = 0; i < SYNCLINK_MAX_PENDING; ++i) {
        sl->pending[i].request = 0;
    }
#endif
#if SYNCLINK_ENABLE_CMD_RX
    sl->newest = 0;
    memset(sl->history, 0, sizeof(sl->history));
#endif
    return SYNCLINK_OK;
}

/* 同序表走 hint，连续 ID 按偏移查找。稀疏乱序表仍可直接使用。 */
const synclink_field_t *sl_find(const synclink_t *sl, uint8_t id, size_t hint)
{
    const synclink_field_t *table = sl->cfg.fields;
    size_t n = sl->cfg.field_count;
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
    if (sl->cfg.on_update) {
        sl->cfg.on_update(sl->cfg.user, field->id);
    }
}

int sl_write(const synclink_t *sl, const uint8_t *frame, size_t len)
{
    if (!sl->cfg.write) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    return sl->cfg.write(sl->cfg.user, frame, len) == len ? SYNCLINK_OK : SYNCLINK_ERR_TX;
}

static int append_field(uint8_t *out, size_t available, const synclink_field_t *f)
{
    if (!f) {
        return SYNCLINK_ERR_NOT_FOUND;
    }
    if (!(f->access & SYNCLINK_PUBLISH)) {
        return SYNCLINK_ERR_ACCESS;
    }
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

/* 原地编码：只留一个完整帧缓冲，不为 ACK 和单字段发送分配全量缓冲。 */
static int send_data(synclink_t *sl, uint8_t *frame, size_t capacity, size_t used)
{
    size_t len;
    int rc = synclink_encode_frame(frame, SYNCLINK_FRAME_SIZE(capacity), SYNCLINK_FRAME_DATA,
                                   frame + SYNCLINK_BODY_OFFSET(capacity), used, &len);
    return rc == SYNCLINK_OK ? sl_write(sl, frame, len) : rc;
}

int synclink_send_field(synclink_t *sl, uint8_t id)
{
    if (!sl) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    enum { limit = SYNCLINK_MAX_VALUE_SIZE + 3 < SYNCLINK_TX_PAYLOAD_SIZE
                       ? SYNCLINK_MAX_VALUE_SIZE + 3 : SYNCLINK_TX_PAYLOAD_SIZE };
    uint8_t frame[SYNCLINK_FRAME_SIZE(limit)];
    int n = append_field(frame + SYNCLINK_BODY_OFFSET(limit), limit, sl_find(sl, id, 0));
    return n < 0 ? n : send_data(sl, frame, limit, (size_t)n);
}

static int send_batch(synclink_t *sl, const uint8_t *ids, size_t count)
{
    uint8_t frame[SYNCLINK_FRAME_SIZE(SYNCLINK_TX_PAYLOAD_SIZE)];
    uint8_t *body = frame + SYNCLINK_BODY_OFFSET(SYNCLINK_TX_PAYLOAD_SIZE);
    uint8_t bits[32];
    if (ids) {
        memset(bits, 0, sizeof(bits));
    }
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        const synclink_field_t *f;
        if (ids) {
            if (seen(bits, ids[i])) {
                return SYNCLINK_ERR_DUP_ID;
            }
            f = sl_find(sl, ids[i], i);
        } else {
            f = &sl->cfg.fields[i];
            if (!(f->access & SYNCLINK_PUBLISH)) {
                continue;
            }
        }
        int n = append_field(body + used, SYNCLINK_TX_PAYLOAD_SIZE - used, f);
        if (n < 0) {
            return n;
        }
        used += (size_t)n;
    }
    return send_data(sl, frame, SYNCLINK_TX_PAYLOAD_SIZE, used);
}

int synclink_send_fields(synclink_t *sl, const uint8_t *ids, size_t count)
{
    if (!sl || !ids || !count || count > 256) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    return send_batch(sl, ids, count);
}

int synclink_send_all(synclink_t *sl)
{
    return sl ? send_batch(sl, NULL, sl->cfg.field_count) : SYNCLINK_ERR_ARGUMENT;
}

/* 先验证整个 DATA，再写回。残缺尾部、非法值等不会造成部分更新。
 * 跳过本端不订阅的字段，允许发送端扩展表。 */
static int handle_data(synclink_t *sl, const uint8_t *body, size_t len)
{
    if (!len) {
        return SYNCLINK_OK;
    }
    uint8_t bits[32];
    for (int pass = 0; pass < 2; ++pass) {
        size_t index = 0;
        for (size_t i = 0; i < len; ) {
            sl_tlv_t tlv;
            int n = sl_read_tlv(&tlv, body + i, len - i);
            if (n < 0) {
                return n;
            }
            i += (size_t)n;
            const synclink_field_t *f = sl_find(sl, tlv.id, index++);
            bool subscribed = f && (f->access & SYNCLINK_SUBSCRIBE);
            if (pass) {
                if (subscribed) {
                    sl_store(f, &tlv);
                }
                continue;
            }
            if (subscribed) {
                int rc = sl_validate(f, &tlv);
                if (rc != SYNCLINK_OK) {
                    return rc;
                }
            }
            /* 单字段通过校验即可写回，无需重复解析或扫描通知表。 */
            if ((size_t)n == len) {
                if (subscribed) {
                    sl_apply(sl, f, &tlv);
                }
                return SYNCLINK_OK;
            }
            if (index == 1) {
                memset(bits, 0, sizeof(bits));
            }
            if (seen(bits, tlv.id)) {
                return SYNCLINK_ERR_DUP_ID;
            }
        }
    }
    /* 回调能看到同一帧内的其它新值，且无需为待通知字段另建队列。 */
    if (sl->cfg.on_update) {
        for (size_t i = 0; i < sl->cfg.field_count; ++i) {
            const synclink_field_t *f = &sl->cfg.fields[i];
            if ((f->access & SYNCLINK_SUBSCRIBE) && (bits[f->id >> 3] & (1u << (f->id & 7)))) {
                sl->cfg.on_update(sl->cfg.user, f->id);
            }
        }
    }
    return SYNCLINK_OK;
}

static int dispatch(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len)
{
    switch (type) {
    case SYNCLINK_FRAME_DATA: return handle_data(user, body, len);
#if SYNCLINK_ENABLE_CMD_RX
    case SYNCLINK_FRAME_CMD: return sl_handle_cmd(user, body, len);
#endif
#if SYNCLINK_MAX_PENDING
    case SYNCLINK_FRAME_ACK: return sl_handle_ack(user, body, len);
#endif
    default: return SYNCLINK_ERR_DISABLED;
    }
}

int synclink_feed(synclink_t *sl, const uint8_t *data, size_t len)
{
    if (!sl) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    return synclink_decoder_feed(&sl->decoder, data, len, dispatch, sl);
}

void synclink_reset_rx(synclink_t *sl)
{
    if (sl && !sl->decoder.active) {
        synclink_decoder_reset(&sl->decoder);
    }
}
