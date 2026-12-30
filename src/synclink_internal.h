#ifndef SYNCLINK_INTERNAL_H
#define SYNCLINK_INTERNAL_H

#include "synclink.h"
#include "synclink_codec_internal.h"
#include <string.h>

static inline bool sl_ready(const synclink_t *sl)
{
    return sl && sl->state.initialized;
}

static inline uint8_t sl_permission(const uint8_t *access, size_t count, const synclink_field_t *f)
{
    return !access ? f->access : (f->id < count ? access[f->id] : 0);
}

static inline uint8_t sl_access(const synclink_binding_t *cfg, const synclink_field_t *field)
{
    return sl_permission(cfg->access, cfg->access_count, field);
}

static inline bool sl_busy(const synclink_t *sl)
{
    return sl->state.decoder.active || sl->state.polling || sl->state.sending;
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
int sl_value_tlv(const synclink_value_t *value, uint8_t limit, sl_tlv_t *tlv);
/* 成功返回值的有效字节数。changed 可为 NULL。 */
int sl_assign(const synclink_field_t *field, size_t capacity, const synclink_value_t *value,
              bool *changed);
int sl_validate(const synclink_field_t *field, const sl_tlv_t *tlv);
/* 两段存储不重叠。常量长度让编译器按目标的对齐规则展开标量复制。 */
static inline void sl_copy_bytes(void *dst, const sl_tlv_t *tlv)
{
    switch (tlv->len) {
    case 1: *(uint8_t *)dst = *tlv->data; break;
    case 2: memcpy(dst, tlv->data, 2); break;
    case 4: memcpy(dst, tlv->data, 4); break;
    case 8: memcpy(dst, tlv->data, 8); break;
    default: if (tlv->len) memcpy(dst, tlv->data, tlv->len); break;
    }
}

void sl_copy_value(void *dst, const sl_tlv_t *tlv);
void sl_apply(synclink_t *sl, const synclink_field_t *field, const sl_tlv_t *tlv);
int sl_write(synclink_t *sl, const uint8_t *frame, size_t len);
int sl_append(uint8_t *out, size_t available, const synclink_field_t *field);
int sl_send_data(synclink_t *sl, size_t used);
int sl_dispatch(void *user, synclink_frame_type_t type, const uint8_t *body, size_t len);

#if SYNCLINK_ENABLE_CMD_RX
int sl_handle_cmd(synclink_t *sl, const uint8_t *body, size_t len);
#endif
#if SYNCLINK_ENABLE_CMD_TX
int sl_handle_ack(synclink_t *sl, const uint8_t *body, size_t len);
#endif

#endif
