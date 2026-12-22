#include "synclink_internal.h"
#include "synclink_crc.h"

synclink_command_t synclink_bytes(uint8_t id, const void *data, size_t len)
{
    synclink_command_t cmd;
    cmd.id = id;
    cmd.type = SYNCLINK_BYTES;
    cmd.value.bytes.data = data;
    cmd.value.bytes.len = len;
    return cmd;
}

synclink_command_t synclink_string(uint8_t id, const char *value)
{
    synclink_command_t cmd = synclink_bytes(id, value, value ? strlen(value) : 0);
    cmd.type = SYNCLINK_STRING;
    return cmd;
}

#if SYNCLINK_MAX_PENDING || SYNCLINK_ENABLE_CMD_RX
static uint32_t read_request(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_request(uint8_t *p, uint32_t request)
{
    for (unsigned i = 0; i < 4; ++i) {
        p[i] = (uint8_t)(request >> (8 * i));
    }
}
#endif

#if SYNCLINK_MAX_PENDING
static int command_tlv(const synclink_command_t *cmd, sl_tlv_t *tlv)
{
    tlv->id = cmd->id;
    tlv->type = (uint8_t)cmd->type;
    if (cmd->type == SYNCLINK_STRING || cmd->type == SYNCLINK_BYTES) {
        size_t len = cmd->value.bytes.len;
        tlv->data = cmd->value.bytes.data;
        if (!tlv->data) {
            return SYNCLINK_ERR_ARGUMENT;
        }
        if (len > SYNCLINK_MAX_VALUE_SIZE ||
            (cmd->type == SYNCLINK_STRING ? memchr(tlv->data, 0, len) != NULL : len == 0)) {
            return SYNCLINK_ERR_RANGE;
        }
        tlv->len = (uint8_t)len;
    } else {
        tlv->len = sl_width(cmd->type);
        if (!tlv->len) {
            return SYNCLINK_ERR_TYPE;
        }
        tlv->data = (const uint8_t *)&cmd->value;
        if (cmd->type == SYNCLINK_BOOL && cmd->value.boolean > 1) {
            return SYNCLINK_ERR_RANGE;
        }
    }
    return SYNCLINK_OK;
}

static synclink_pending_t *free_slot(synclink_t *sl)
{
    synclink_pending_t *slot = NULL;
    for (size_t i = 0; i < SYNCLINK_MAX_PENDING; ++i) {
        synclink_pending_t *p = &sl->pending[i];
        if (!p->request) {
            if (!slot) {
                slot = p;
            }
        } else if ((uint32_t)(sl->next_request - p->request) >= SYNCLINK_CMD_WINDOW) {
            /* 即使有空槽，也不能让待重传的请求滑出对端去重窗口。 */
            return NULL;
        }
    }
    return slot;
}

int synclink_send_command(synclink_t *sl, synclink_command_t cmd, uint32_t *request)
{
    if (!sl || !sl->cfg.write) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (!sl->cfg.now_ms) {
        return SYNCLINK_ERR_CLOCK;
    }
    sl_tlv_t tlv;
    int rc = command_tlv(&cmd, &tlv);
    if (rc != SYNCLINK_OK) {
        return rc;
    }
    synclink_pending_t *p = free_slot(sl);
    if (!p) {
        return SYNCLINK_ERR_FULL;
    }
    uint32_t seq = sl->next_request;
    uint8_t *body = p->frame + SYNCLINK_BODY_OFFSET(SYNCLINK_CMD_BODY_SIZE);
    write_request(body, seq);
    sl_write_tlv(body + 4, &tlv);
    size_t len;
    rc = synclink_encode_frame(p->frame, sizeof(p->frame), SYNCLINK_FRAME_CMD,
                               body, 4 + sl_tlv_size(tlv.len), &len);
    if (rc != SYNCLINK_OK) {
        return rc;
    }

    /* 先登记再写出，允许传输层立即送回 ACK。请求号 0 保留给空槽。 */
    sl->next_request = seq == UINT32_MAX ? 1 : seq + 1;
    p->id = cmd.id;
    p->len = (uint16_t)len;
    p->retries = 0;
    p->sent_ms = sl->cfg.now_ms(sl->cfg.user);
    p->request = seq;
    ++sl->pending_count;
    rc = sl_write(sl, p->frame, len);
    if (rc != SYNCLINK_OK) {
        if (p->request == seq) {
            p->request = 0;
            --sl->pending_count;
        }
        return rc;
    }
    if (request) {
        *request = seq;
    }
    return SYNCLINK_OK;
}

static void complete(synclink_t *sl, synclink_pending_t *p, int status)
{
    uint32_t request = p->request;
    p->request = 0;
    --sl->pending_count;
    if (sl->cfg.on_result) {
        sl->cfg.on_result(sl->cfg.user, request, p->id, status);
    }
}

int sl_handle_ack(synclink_t *sl, const uint8_t *body, size_t len)
{
    if (len != 5 || body[4] > -SYNCLINK_ERR_RANGE || !read_request(body)) {
        return SYNCLINK_ERR_FRAME;
    }
    uint32_t request = read_request(body);
    for (size_t i = 0; i < SYNCLINK_MAX_PENDING; ++i) {
        if (sl->pending[i].request == request) {
            complete(sl, &sl->pending[i], -(int)body[4]);
            break;
        }
    }
    return SYNCLINK_OK; /* 迟到或重复的 ACK 不触发第二次通知 */
}

size_t synclink_pending_count(const synclink_t *sl)
{
    return sl ? sl->pending_count : 0;
}

int synclink_poll(synclink_t *sl)
{
    if (!sl) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (sl->polling || sl->decoder.active) {
        return SYNCLINK_ERR_BUSY;
    }
    if (!sl->pending_count) {
        return SYNCLINK_OK;
    }
    sl->polling = true;
    uint32_t next = sl->next_request;
    uint32_t now = sl->cfg.now_ms(sl->cfg.user);
    int result = SYNCLINK_OK;
    for (size_t i = 0; i < SYNCLINK_MAX_PENDING; ++i) {
        synclink_pending_t *p = &sl->pending[i];
        /* 回调可能登记新请求，其发送时刻可能晚于本轮 now。 */
        if (!p->request || (uint32_t)(p->request - next) < UINT32_C(0x80000000) ||
            (uint32_t)(now - p->sent_ms) < SYNCLINK_CMD_ACK_TIMEOUT_MS) {
            continue;
        }
#if SYNCLINK_CMD_MAX_RETRIES
        if (p->retries < SYNCLINK_CMD_MAX_RETRIES) {
            ++p->retries;
            p->sent_ms = now;
            if (sl_write(sl, p->frame, p->len) != SYNCLINK_OK) {
                result = SYNCLINK_ERR_TX;
            }
            continue;
        }
#endif
        complete(sl, p, SYNCLINK_ERR_TIMEOUT);
    }
    sl->polling = false;
    return result;
}
#else
int synclink_send_command(synclink_t *sl, synclink_command_t cmd, uint32_t *request)
{
    (void)sl; (void)cmd; (void)request;
    return SYNCLINK_ERR_DISABLED;
}
size_t synclink_pending_count(const synclink_t *sl) { (void)sl; return 0; }
int synclink_poll(synclink_t *sl) { return sl ? SYNCLINK_OK : SYNCLINK_ERR_ARGUMENT; }
#endif

#if SYNCLINK_ENABLE_CMD_RX
static int apply_command(synclink_t *sl, const sl_tlv_t *tlv)
{
    const synclink_field_t *f = sl_find(sl, tlv->id, 0);
    if (!f) {
        return SYNCLINK_ERR_NOT_FOUND;
    }
    if (!(f->access & SYNCLINK_WRITABLE)) {
        return SYNCLINK_ERR_ACCESS;
    }
    int rc = sl_validate(f, tlv);
    if (rc != SYNCLINK_OK) {
        return rc;
    }
    if (sl->cfg.accept_command) {
        synclink_command_t cmd;
        cmd.id = f->id;
        cmd.type = (synclink_dtype_t)f->type;
        if (f->type == SYNCLINK_STRING || f->type == SYNCLINK_BYTES) {
            cmd.value.bytes.data = tlv->data;
            cmd.value.bytes.len = tlv->len;
        } else {
            sl_copy_value(&cmd.value, tlv);
        }
        if (!sl->cfg.accept_command(sl->cfg.user, &cmd)) {
            return SYNCLINK_ERR_REJECTED;
        }
    }
    sl_apply(sl, f, tlv);
    return SYNCLINK_OK;
}

/* history[0] 是最新请求。status=0 表示未见，其余为 ACK 字节加一。
 * 只记录结果，不缓存用户数据；每次重传都能重放原 ACK（包括拒绝）。 */
static int command_result(synclink_t *sl, uint32_t request, const sl_tlv_t *tlv, uint16_t checksum)
{
    uint32_t distance = request - sl->newest;
    if (!sl->newest || (distance && distance < UINT32_C(0x80000000))) {
        size_t shift = distance < SYNCLINK_CMD_WINDOW ? (size_t)distance : SYNCLINK_CMD_WINDOW;
        if (shift < SYNCLINK_CMD_WINDOW) {
            memmove(sl->history + shift, sl->history,
                    (SYNCLINK_CMD_WINDOW - shift) * sizeof(sl->history[0]));
        }
        memset(sl->history, 0, shift * sizeof(sl->history[0]));
        sl->newest = request;
    }

    uint32_t age = sl->newest - request;
    if (age >= SYNCLINK_CMD_WINDOW) {
        return SYNCLINK_ERR_STALE;
    }
    if (sl->history[age].status) {
        /* 对端重启后若复用旧请求号，不能把旧 ACK 当作新设置的成功确认。 */
        if (sl->history[age].id != tlv->id || sl->history[age].checksum != checksum) {
            return SYNCLINK_ERR_STALE;
        }
        return 1 - (int)sl->history[age].status;
    }

    /* 允许不同字段乱序到达，但不能用迟到的旧设置覆盖同字段的新设置。 */
    for (size_t i = 0; i < age; ++i) {
        if (sl->history[i].status && sl->history[i].id == tlv->id) {
            return SYNCLINK_ERR_STALE;
        }
    }
    int status = apply_command(sl, tlv);
    sl->history[age].checksum = checksum;
    sl->history[age].id = tlv->id;
    sl->history[age].status = (uint8_t)(1 - status);
    return status;
}

int sl_handle_cmd(synclink_t *sl, const uint8_t *body, size_t len)
{
    sl_tlv_t tlv;
    if (len < 4 || !read_request(body)) {
        return SYNCLINK_ERR_FRAME;
    }
    int nbytes = sl_read_tlv(&tlv, body + 4, len - 4);
    if (nbytes < 0 || (size_t)nbytes != len - 4) {
        return SYNCLINK_ERR_FRAME;
    }
    if (!sl->cfg.write) {
        return SYNCLINK_ERR_ACCESS;
    }
    uint32_t request = read_request(body);
    uint8_t ack[5];
    write_request(ack, request);
    uint16_t checksum = synclink_crc16(body + 4, len - 4);
    ack[4] = (uint8_t)-command_result(sl, request, &tlv, checksum);
    uint8_t frame[SYNCLINK_FRAME_SIZE(sizeof(ack))];
    size_t n;
    int rc = synclink_encode_frame(frame, sizeof(frame), SYNCLINK_FRAME_ACK, ack, sizeof(ack), &n);
    return rc == SYNCLINK_OK ? sl_write(sl, frame, n) : rc;
}
#endif
