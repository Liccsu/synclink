#ifndef SYNCLINK_INTERNAL_H
#define SYNCLINK_INTERNAL_H

#include "synclink.h"
#include "synclink_codec_internal.h"
#include <string.h>

static inline bool sl_ready(const synclink_t *sl)
{
    return sl && sl->state.initialized;
}

static inline uint8_t sl_access(const synclink_config_t *cfg, const synclink_field_t *field)
{
    if (!cfg->access) {
        return field->access;
    }
    return field->id < cfg->access_count ? cfg->access[field->id] : 0;
}

static inline bool sl_bit(const uint8_t *bits, uint8_t id)
{
    return (bits[id >> 3] & (1u << (id & 7))) != 0;
}

static inline void sl_set(uint8_t *bits, uint8_t id)
{
    bits[id >> 3] |= (uint8_t)(1u << (id & 7));
}

/* TLV: ID, TYPE:4 | LEN:4, [LEN8 if LEN >= 15], VALUE */
typedef struct {
    const uint8_t *data;
    uint8_t id, type, len;
} sl_tlv_t;

static inline size_t sl_tlv_size(uint8_t len)
{
    return 2u + (len >= 15u) + len;
}

/* 成功返回 TLV 总长度，剩余字节不足或格式错误时返回负数。 */
int sl_read_tlv(sl_tlv_t *tlv, const uint8_t *body, size_t remaining);
void sl_write_tlv(uint8_t *out, const sl_tlv_t *tlv);
uint8_t sl_width(synclink_dtype_t type);
const synclink_field_t *sl_find(const synclink_t *sl, uint8_t id, size_t hint);
int sl_validate(const synclink_field_t *field, const sl_tlv_t *tlv);
void sl_copy_value(void *dst, const sl_tlv_t *tlv);
void sl_apply(synclink_t *sl, const synclink_field_t *field, const sl_tlv_t *tlv);
int sl_write(synclink_t *sl, const uint8_t *frame, size_t len);
int sl_append(uint8_t *out, size_t available, const synclink_field_t *field);
int sl_send_data(synclink_t *sl, size_t used);
int sl_dispatch(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len);

static inline int sl_feed(synclink_t *sl, const uint8_t *data, size_t len,
                          synclink_frame_cb callback, void *user)
{
    if (!sl_ready(sl) || (!data && len)) {
        return SYNCLINK_ERR_ARGUMENT;
    }
    if (!sl->storage->rx_size) {
        return SYNCLINK_ERR_DISABLED;
    }
    if (len == 1 && sl_push_byte(&sl->state.decoder, sl->storage->rx,
                                 sl->storage->rx_capacity, *data)) {
        return SYNCLINK_OK;
    }
    return sl_decode(&sl->state.decoder, sl->storage->rx, sl->storage->rx_size,
                     data, len, callback, user);
}

#if SYNCLINK_ENABLE_CMD_RX
int sl_handle_cmd(synclink_t *sl, const uint8_t *body, size_t len);
#endif
#if SYNCLINK_ENABLE_CMD_TX
int sl_handle_ack(synclink_t *sl, const uint8_t *body, size_t len);
#endif

#endif
