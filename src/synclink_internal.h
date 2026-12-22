#ifndef SYNCLINK_INTERNAL_H
#define SYNCLINK_INTERNAL_H

#include "synclink.h"
#include <string.h>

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
int sl_write(const synclink_t *sl, const uint8_t *frame, size_t len);

#if SYNCLINK_ENABLE_CMD_RX
int sl_handle_cmd(synclink_t *sl, const uint8_t *body, size_t len);
#endif
#if SYNCLINK_MAX_PENDING
int sl_handle_ack(synclink_t *sl, const uint8_t *body, size_t len);
#endif

#endif
