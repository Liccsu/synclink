/**
 * synclink.c - 数据同步层实现
 */
#include "synclink.h"
#include <string.h>

uint8_t synclink_dtype_size(synclink_dtype_t dtype)
{
    switch (dtype) {
    case SYNCLINK_DT_U8:
    case SYNCLINK_DT_I8:
    case SYNCLINK_DT_BOOL: return 1;
    case SYNCLINK_DT_U16:
    case SYNCLINK_DT_I16:  return 2;
    case SYNCLINK_DT_U32:
    case SYNCLINK_DT_I32:
    case SYNCLINK_DT_F32:  return 4;
    case SYNCLINK_DT_U64:
    case SYNCLINK_DT_I64:
    case SYNCLINK_DT_F64:  return 8;
    case SYNCLINK_DT_STRING: return 0; /* 变长 */
    default: return 0;
    }
}

/* 在字段表中按 id 查找已占用槽位，未找到返回 NULL */
static synclink_field_t *find_field(synclink_t *sl, uint8_t id)
{
    uint8_t i;
    for (i = 0; i < SYNCLINK_MAX_FIELDS; i++) {
        if (sl->fields[i].used && sl->fields[i].id == id) {
            return &sl->fields[i];
        }
    }
    return NULL;
}

/* 取字段当前值的有效字节数：STRING 用 strnlen，定长类型用类型宽度 */
static uint8_t field_value_len(const synclink_field_t *f)
{
    if (f->dtype == SYNCLINK_DT_STRING) {
        const char *s = (const char *)f->ptr;
        uint8_t n = 0;
        while (n < f->max_len && s[n] != '\0') {
            n++;
        }
        return n;
    }
    return synclink_dtype_size(f->dtype);
}

/* 把一个字段写成 TLV 追加到 buf。返回写入字节数，不足返回 -1 */
static int append_tlv(uint8_t *buf, uint16_t cap, const synclink_field_t *f)
{
    uint8_t vlen = field_value_len(f);
    if ((uint16_t)(SYNCLINK_TLV_HEADER + vlen) > cap) {
        return -1;
    }
    buf[0] = f->id;
    buf[1] = (uint8_t)f->dtype;
    buf[2] = vlen;
    memcpy(&buf[3], f->ptr, vlen);
    return (int)(SYNCLINK_TLV_HEADER + vlen);
}

int synclink_init(synclink_t *sl, const synclink_config_t *cfg,
                  const synclink_transport_t *transport)
{
    if (sl == NULL || transport == NULL ||
        transport->write == NULL || transport->now_ms == NULL) {
        return SYNCLINK_ERR_NULL;
    }
    memset(sl, 0, sizeof(*sl));
    sl->transport = *transport;
    if (cfg != NULL) {
        sl->cfg = *cfg;
    }
    synclink_decoder_init(&sl->decoder, NULL, NULL); /* cb 在 feed 时按实例绑定 */
    sl->next_seq = 1;
    return SYNCLINK_OK;
}

int synclink_register_field(synclink_t *sl, uint8_t id, synclink_dtype_t dtype,
                            void *ptr, uint8_t max_len)
{
    uint8_t i;
    int free_slot = -1;

    if (sl == NULL || ptr == NULL) {
        return SYNCLINK_ERR_NULL;
    }
    if (dtype == SYNCLINK_DT_STRING) {
        if (max_len == 0 || max_len > (SYNCLINK_MAX_STRING_LEN + 1)) {
            return SYNCLINK_ERR_RANGE;
        }
    }
    for (i = 0; i < SYNCLINK_MAX_FIELDS; i++) {
        if (sl->fields[i].used) {
            if (sl->fields[i].id == id) {
                return SYNCLINK_ERR_DUP_ID;
            }
        } else if (free_slot < 0) {
            free_slot = (int)i;
        }
    }
    if (free_slot < 0) {
        return SYNCLINK_ERR_FULL;
    }
    sl->fields[free_slot].id      = id;
    sl->fields[free_slot].dtype   = dtype;
    sl->fields[free_slot].ptr     = ptr;
    sl->fields[free_slot].max_len = max_len;
    sl->fields[free_slot].used    = 1;
    return SYNCLINK_OK;
}

/* 编码并通过 transport 发送一帧 */
static int emit_frame(synclink_t *sl, synclink_frame_type_t type, uint8_t seq,
                      const uint8_t *payload, uint16_t len)
{
    uint8_t frame[SYNCLINK_FRAME_OVERHEAD + SYNCLINK_TX_PAYLOAD_SIZE];
    int n = synclink_encode_frame(frame, sizeof(frame), type, seq, payload, len);
    uint16_t written;
    if (n < 0) {
        return n;
    }
    written = sl->transport.write(sl->transport.ctx, frame, (uint16_t)n);
    return (written == (uint16_t)n) ? SYNCLINK_OK : SYNCLINK_ERR_TX;
}

int synclink_send_field(synclink_t *sl, uint8_t id)
{
    uint8_t payload[SYNCLINK_TX_PAYLOAD_SIZE];
    synclink_field_t *f;
    int n;
    if (sl == NULL) {
        return SYNCLINK_ERR_NULL;
    }
    f = find_field(sl, id);
    if (f == NULL) {
        return SYNCLINK_ERR_NOT_FOUND;
    }
    n = append_tlv(payload, sizeof(payload), f);
    if (n < 0) {
        return SYNCLINK_ERR_OVERFLOW;
    }
    return emit_frame(sl, SYNCLINK_FRAME_DATA, 0, payload, (uint16_t)n);
}

int synclink_send_all(synclink_t *sl)
{
    uint8_t payload[SYNCLINK_TX_PAYLOAD_SIZE];
    uint16_t off = 0;
    uint8_t i;
    if (sl == NULL) {
        return SYNCLINK_ERR_NULL;
    }
    for (i = 0; i < SYNCLINK_MAX_FIELDS; i++) {
        if (sl->fields[i].used) {
            int n = append_tlv(&payload[off], (uint16_t)(sizeof(payload) - off),
                               &sl->fields[i]);
            if (n < 0) {
                return SYNCLINK_ERR_OVERFLOW;
            }
            off += (uint16_t)n;
        }
    }
    return emit_frame(sl, SYNCLINK_FRAME_DATA, 0, payload, off);
}

/* 分配下一个非零序列号（0 保留给 DATA 帧不参与 ACK） */
static uint8_t alloc_seq(synclink_t *sl)
{
    uint8_t s = sl->next_seq++;
    if (sl->next_seq == 0) {
        sl->next_seq = 1;
    }
    return s;
}

int synclink_send_command(synclink_t *sl, uint8_t id, synclink_dtype_t dtype,
                          const void *val, uint8_t len)
{
    uint8_t i;
    int slot = -1;
    uint8_t seq;
    synclink_pending_t *p;
    uint8_t vlen;
    int n;

    if (sl == NULL || val == NULL) {
        return SYNCLINK_ERR_NULL;
    }
    /* 校验长度：定长类型须与类型宽度一致；STRING 不超过配置上限 */
    if (dtype == SYNCLINK_DT_STRING) {
        if (len > SYNCLINK_MAX_STRING_LEN) {
            return SYNCLINK_ERR_RANGE;
        }
        vlen = len;
    } else {
        vlen = synclink_dtype_size(dtype);
        if (vlen == 0 || len != vlen) {
            return SYNCLINK_ERR_TYPE;
        }
    }

    for (i = 0; i < SYNCLINK_MAX_PENDING; i++) {
        if (!sl->pending[i].used) {
            slot = (int)i;
            break;
        }
    }
    if (slot < 0) {
        return SYNCLINK_ERR_FULL;
    }

    seq = alloc_seq(sl);
    p = &sl->pending[slot];
    {
        uint8_t tlv[SYNCLINK_TLV_HEADER + SYNCLINK_MAX_STRING_LEN];
        tlv[0] = id;
        tlv[1] = (uint8_t)dtype;
        tlv[2] = vlen;
        memcpy(&tlv[3], val, vlen);
        n = synclink_encode_frame(p->frame, sizeof(p->frame),
                                  SYNCLINK_FRAME_CMD, seq, tlv,
                                  (uint16_t)(SYNCLINK_TLV_HEADER + vlen));
    }
    if (n < 0) {
        return n;
    }

    p->seq       = seq;
    p->retries   = 0;
    p->frame_len = (uint16_t)n;
    p->sent_ms   = sl->transport.now_ms(sl->transport.ctx);
    p->used      = 1;

    if (sl->transport.write(sl->transport.ctx, p->frame, p->frame_len) != p->frame_len) {
        p->used = 0;
        return SYNCLINK_ERR_TX;
    }
    return (int)seq;
}

/* 把收到的值写入字段。STRING 截断到 max_len-1 并补 '\0' */
static void write_field_value(synclink_field_t *f, const uint8_t *value, uint8_t len)
{
    if (f->dtype == SYNCLINK_DT_STRING) {
        uint8_t cap = (f->max_len > 0) ? (uint8_t)(f->max_len - 1) : 0;
        uint8_t n = (len < cap) ? len : cap;
        memcpy(f->ptr, value, n);
        ((char *)f->ptr)[n] = '\0';
    } else {
        memcpy(f->ptr, value, synclink_dtype_size(f->dtype));
    }
}

/* 处理 DATA 帧：遍历 TLV，类型匹配则写回字段镜像并通知 */
static void handle_data(synclink_t *sl, const uint8_t *payload, uint16_t len)
{
    uint16_t off = 0;
    while ((uint16_t)(off + SYNCLINK_TLV_HEADER) <= len) {
        uint8_t id    = payload[off];
        uint8_t dtype = payload[off + 1];
        uint8_t vlen  = payload[off + 2];
        const uint8_t *value = &payload[off + 3];
        synclink_field_t *f;

        if ((uint16_t)(off + SYNCLINK_TLV_HEADER + vlen) > len) {
            break; /* 残缺 TLV，停止解析 */
        }
        f = find_field(sl, id);
        if (f != NULL && (uint8_t)f->dtype == dtype) {
            write_field_value(f, value, vlen);
            if (sl->cfg.on_data != NULL) {
                sl->cfg.on_data(sl, id);
            }
        }
        off += (uint16_t)(SYNCLINK_TLV_HEADER + vlen);
    }
}

/* 处理 CMD 帧：取单个 TLV，校验并应用，回 ACK */
static void handle_cmd(synclink_t *sl, uint8_t seq, const uint8_t *payload, uint16_t len)
{
    synclink_ack_status_t status;
    uint8_t id, dtype, vlen;
    const uint8_t *value;
    synclink_field_t *f;
    uint8_t ack[2];

    if (len < SYNCLINK_TLV_HEADER) {
        return; /* 残缺，不回 ACK */
    }
    id    = payload[0];
    dtype = payload[1];
    vlen  = payload[2];
    value = &payload[3];
    if ((uint16_t)(SYNCLINK_TLV_HEADER + vlen) > len) {
        return;
    }

    f = find_field(sl, id);
    if (f == NULL) {
        status = SYNCLINK_ACK_UNKNOWN_FIELD;
    } else if ((uint8_t)f->dtype != dtype) {
        status = SYNCLINK_ACK_TYPE_MISMATCH;
    } else if (sl->cfg.on_command != NULL) {
        status = sl->cfg.on_command(sl, id, (synclink_dtype_t)dtype, value, vlen);
        if (status == SYNCLINK_ACK_OK) {
            write_field_value(f, value, vlen);
        }
    } else {
        write_field_value(f, value, vlen); /* 无回调则默认应用 */
        status = SYNCLINK_ACK_OK;
    }

    ack[0] = seq;
    ack[1] = (uint8_t)status;
    (void)emit_frame(sl, SYNCLINK_FRAME_ACK, seq, ack, 2);
}

/* 处理 ACK 帧：匹配 pending 并移除，触发回调 */
static void handle_ack(synclink_t *sl, const uint8_t *payload, uint16_t len)
{
    uint8_t req_seq, status, i;
    if (len < 2) {
        return;
    }
    req_seq = payload[0];
    status  = payload[1];
    for (i = 0; i < SYNCLINK_MAX_PENDING; i++) {
        if (sl->pending[i].used && sl->pending[i].seq == req_seq) {
            sl->pending[i].used = 0;
            if (sl->cfg.on_ack != NULL) {
                sl->cfg.on_ack(sl, req_seq, status);
            }
            return;
        }
    }
}

/* 解析器整帧就绪回调：按帧类型分发 */
static void frame_dispatch(void *user, synclink_frame_type_t type,
                           uint8_t seq, const uint8_t *payload, uint16_t len)
{
    synclink_t *sl = (synclink_t *)user;
    switch (type) {
    case SYNCLINK_FRAME_DATA: handle_data(sl, payload, len); break;
    case SYNCLINK_FRAME_CMD:  handle_cmd(sl, seq, payload, len); break;
    case SYNCLINK_FRAME_ACK:  handle_ack(sl, payload, len); break;
    default: break;
    }
}

void synclink_feed(synclink_t *sl, const uint8_t *data, uint16_t len)
{
    if (sl == NULL || data == NULL) {
        return;
    }
    /* 绑定回调与 user 到本实例（init 时无法引用实例地址，故此处确保绑定） */
    sl->decoder.cb   = frame_dispatch;
    sl->decoder.user = sl;
    synclink_decoder_feed(&sl->decoder, data, len);
}

void synclink_poll(synclink_t *sl)
{
    uint8_t i;
    uint32_t now;
    if (sl == NULL) {
        return;
    }
    now = sl->transport.now_ms(sl->transport.ctx);
    for (i = 0; i < SYNCLINK_MAX_PENDING; i++) {
        synclink_pending_t *p = &sl->pending[i];
        if (!p->used) {
            continue;
        }
        if ((uint32_t)(now - p->sent_ms) < SYNCLINK_CMD_ACK_TIMEOUT_MS) {
            continue;
        }
        if (p->retries >= SYNCLINK_CMD_MAX_RETRIES) {
            uint8_t seq = p->seq;
            p->used = 0;
            if (sl->cfg.on_cmd_fail != NULL) {
                sl->cfg.on_cmd_fail(sl, seq);
            }
            continue;
        }
        p->retries++;
        p->sent_ms = now;
        (void)sl->transport.write(sl->transport.ctx, p->frame, p->frame_len);
    }
}

uint8_t synclink_pending_count(const synclink_t *sl)
{
    uint8_t i, c = 0;
    if (sl == NULL) {
        return 0;
    }
    for (i = 0; i < SYNCLINK_MAX_PENDING; i++) {
        if (sl->pending[i].used) {
            c++;
        }
    }
    return c;
}
