#include "synclink_internal.h"

/* 校验和提交分离。失败时不改动旧会话、业务变量或尚未完成的命令。 */
static uint8_t remote_window(const synclink_storage_t *s, const synclink_config_t *cfg)
{
    return cfg->peer_window ? cfg->peer_window : (s->window ? s->window : SYNCLINK_CMD_WINDOW);
}

static int failure(synclink_report_t *r, int code, synclink_check_t item,
                   uint32_t required, uint32_t available)
{
    if (r) {
        r->item = item;
        r->required = required;
        r->available = available;
    }
    return code;
}

static int check_field(const synclink_storage_t *s, const synclink_config_t *cfg,
                       const synclink_field_t *f, synclink_report_t *r)
{
    if (!f->ptr || !f->access ||
        (f->access & ~(SYNCLINK_PUBLISH | SYNCLINK_SUBSCRIBE | SYNCLINK_WRITABLE))) {
        return failure(r, SYNCLINK_ERR_ARGUMENT, SYNCLINK_CHECK_FIELD, 0, 0);
    }
    uint8_t access = sl_permission(cfg->access, cfg->access_count, f);
    if (access & ~f->access) {
        return failure(r, SYNCLINK_ERR_ACCESS, SYNCLINK_CHECK_ACCESS, access, f->access);
    }
    bool pub = (access & SYNCLINK_PUBLISH) != 0;
    bool sub = (access & SYNCLINK_SUBSCRIBE) != 0;
    bool cmd = (access & SYNCLINK_WRITABLE) != 0;
    if (cmd && !s->window) {
        return failure(r, SYNCLINK_ERR_DISABLED, SYNCLINK_CHECK_COMMAND_RX, 1, 0);
    }
    if (f->type == SYNCLINK_STRING || f->type == SYNCLINK_BYTES) {
        size_t max = access ? s->value_size : 255u;
        max += (f->type == SYNCLINK_STRING);
        if (!f->size || f->size > max) {
            return failure(r, SYNCLINK_ERR_RANGE, SYNCLINK_CHECK_VALUE,
                           f->size ? (uint32_t)f->size : 1, f->size ? (uint32_t)max : 0);
        }
    } else {
        uint8_t width = sl_width((synclink_dtype_t)f->type);
        if (!width || f->size != width) {
            return failure(r, SYNCLINK_ERR_TYPE, SYNCLINK_CHECK_FIELD, width, (uint32_t)f->size);
        }
    }
    /* 空字符串也需要两字节头。其它类型的长度固定，一项就放不下时必须拒绝。 */
    uint16_t maximum = (uint16_t)sl_tlv_size((uint8_t)(f->size - (f->type == SYNCLINK_STRING)));
    uint16_t minimum = f->type == SYNCLINK_STRING ? 2u : maximum;
    if (pub && s->tx_size < minimum) {
        return failure(r, s->tx_size ? SYNCLINK_ERR_OVERFLOW : SYNCLINK_ERR_DISABLED,
                       SYNCLINK_CHECK_TX, minimum, s->tx_size);
    }
    unsigned extra = cmd ? 4u : 0u;
    if ((sub || cmd) && s->rx_size < minimum + extra) {
        return failure(r, s->rx_size ? SYNCLINK_ERR_OVERFLOW : SYNCLINK_ERR_DISABLED,
                       SYNCLINK_CHECK_RX, minimum + extra, s->rx_size);
    }
    if ((pub || cmd) && !cfg->write) {
        return failure(r, SYNCLINK_ERR_ARGUMENT, SYNCLINK_CHECK_WRITE, 1, 0);
    }
    if (r) {
        if (pub) {
            r->tx_all += maximum;
            if (r->tx_single < maximum) r->tx_single = maximum;
        }
        if ((sub || cmd) && r->rx_single < maximum + extra) {
            r->rx_single = (uint16_t)(maximum + extra);
        }
        if (sub && cmd && r->direct_write_id == SYNCLINK_NO_FIELD) {
            r->direct_write_id = f->id;
        }
    }
    return SYNCLINK_OK;
}

static int validate(const synclink_t *sl, const synclink_config_t *cfg, synclink_report_t *r)
{
    if (r) {
        *r = (synclink_report_t){.field_id = SYNCLINK_NO_FIELD, .direct_write_id = SYNCLINK_NO_FIELD};
    }
    if (!sl || !sl->storage || !cfg || cfg->field_count > 256 ||
        (cfg->field_count && !cfg->fields) || cfg->access_count > 256 ||
        (!!cfg->access != !!cfg->access_count)) {
        return failure(r, SYNCLINK_ERR_ARGUMENT, SYNCLINK_CHECK_CONFIG, 0, 0);
    }
    const synclink_storage_t *s = sl->storage;
    if (r) {
        r->tx_capacity = s->tx_size;
        r->rx_capacity = s->rx_size;
    }
    if (cfg->ack_timeout_ms > INT32_MAX) {
        return failure(r, SYNCLINK_ERR_RANGE, SYNCLINK_CHECK_TIMEOUT, cfg->ack_timeout_ms, INT32_MAX);
    }
    if (cfg->max_attempts > 256) {
        return failure(r, SYNCLINK_ERR_RANGE, SYNCLINK_CHECK_ATTEMPTS, cfg->max_attempts, 256);
    }
    if (cfg->accept_command && !s->window) {
        return failure(r, SYNCLINK_ERR_DISABLED, SYNCLINK_CHECK_COMMAND_RX, 1, 0);
    }
    uint8_t window = remote_window(s, cfg);
    if (s->slots > window) {
        return failure(r, SYNCLINK_ERR_RANGE, SYNCLINK_CHECK_WINDOW, s->slots, window);
    }
    /* 默认实例有槽位，但纯 DATA 不需要时钟。命令配置代表显式启用发送。 */
    if (cfg->send_commands || cfg->on_result || cfg->first_request || cfg->max_attempts ||
        cfg->ack_timeout_ms || cfg->peer_window) {
        if (!s->slots) return failure(r, SYNCLINK_ERR_DISABLED, SYNCLINK_CHECK_COMMAND_TX, 1, 0);
        if (!cfg->write) return failure(r, SYNCLINK_ERR_ARGUMENT, SYNCLINK_CHECK_WRITE, 1, 0);
        if (!cfg->now_ms) return failure(r, SYNCLINK_ERR_CLOCK, SYNCLINK_CHECK_CLOCK, 1, 0);
        if (r) r->rx_single = 5;
    }

    uint8_t ids[32] = {0};
    for (size_t i = 0; i < cfg->field_count; ++i) {
        const synclink_field_t *f = &cfg->fields[i];
        if (r) {
            r->field_id = f->id;
            r->type = f->type;
        }
        if (sl_bit(ids, f->id)) {
            return failure(r, SYNCLINK_ERR_DUP_ID, SYNCLINK_CHECK_FIELD, 0, 0);
        }
        sl_set(ids, f->id);
        int rc = check_field(s, cfg, f, r);
        if (rc) return rc;
    }
    if (r) {
        r->field_id = SYNCLINK_NO_FIELD;
        r->type = 0;
    }
    for (size_t i = 0; i < cfg->access_count; ++i) {
        if (cfg->access[i] && !sl_bit(ids, (uint8_t)i)) {
            if (r) r->field_id = (uint16_t)i;
            return failure(r, SYNCLINK_ERR_NOT_FOUND, SYNCLINK_CHECK_ACCESS, cfg->access[i], 0);
        }
    }
    return SYNCLINK_OK;
}

#if SYNCLINK_ENABLE_DIAGNOSTICS
int synclink_check(const synclink_t *sl, const synclink_config_t *cfg, synclink_report_t *report)
{
    return validate(sl, cfg, report);
}
#endif

int synclink_init(synclink_t *sl, const synclink_config_t *cfg)
{
    if (!sl || !sl->storage || !cfg) return SYNCLINK_ERR_ARGUMENT;
    if (sl_busy(sl)) return SYNCLINK_ERR_BUSY;
#if SYNCLINK_ENABLE_MANAGER
    if (sl->state.route) return SYNCLINK_ERR_BUSY;
#endif
    int rc = validate(sl, cfg, NULL);
    if (rc != SYNCLINK_OK) return rc;

    sl->state.cfg = (synclink_binding_t){
        .write = cfg->write, .now_ms = cfg->now_ms, .user = cfg->user,
        .fields = cfg->fields, .field_count = (uint16_t)cfg->field_count,
        .access = cfg->access, .access_count = (uint16_t)cfg->access_count,
        .on_update = cfg->on_update
    };
    sl->state.decoder = (synclink_decoder_state_t){0};
#if SYNCLINK_ENABLE_CMD_TX
    if (sl->storage->outbox) {
        *sl->storage->outbox = (synclink_outbox_t){
            .on_result = cfg->on_result, .next_request = cfg->first_request ? cfg->first_request : 1,
            .ack_timeout_ms = cfg->ack_timeout_ms ? cfg->ack_timeout_ms : SYNCLINK_CMD_ACK_TIMEOUT_MS,
            .max_attempts = cfg->max_attempts ? cfg->max_attempts : 1u + SYNCLINK_CMD_MAX_RETRIES,
            .peer_window = remote_window(sl->storage, cfg)
        };
        for (size_t i = 0; i < sl->storage->slots; ++i) sl->storage->pending[i].request = 0;
    }
#endif
#if SYNCLINK_ENABLE_CMD_RX
    if (sl->storage->inbox) {
        *sl->storage->inbox = (synclink_inbox_t){.accept_command = cfg->accept_command};
        memset(sl->storage->history, 0, sl->storage->window * sizeof(sl->storage->history[0]));
    }
#endif
    sl->state.initialized = true;
    return SYNCLINK_OK;
}
