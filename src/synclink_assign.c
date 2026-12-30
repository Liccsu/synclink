#include "synclink_internal.h"

/* 字段已在初始化时校验固定宽度和单帧容量。赋值采用本机字节序。
 * 返回有效值长度或负错误码，供立即发送复用。只有合并模式需要比较旧值。 */
int sl_assign(const synclink_field_t *field, size_t capacity,
              const synclink_value_t *value, bool *changed)
{
    if (field->type != value->type) return SYNCLINK_ERR_TYPE;
    uint8_t *dst = field->ptr;
    sl_tlv_t tlv;
    bool text = field->type == SYNCLINK_STRING;
    if (text || field->type == SYNCLINK_BYTES) {
        int rc = sl_value_tlv(value, UINT8_MAX, &tlv);
        if (rc) return rc;
        if (text) {
            if (tlv.len >= field->size) return SYNCLINK_ERR_RANGE;
            if (sl_tlv_size(tlv.len) > capacity) return SYNCLINK_ERR_OVERFLOW;
        } else if (tlv.len != field->size) {
            return SYNCLINK_ERR_TYPE;
        }
    } else {
        if (field->type == SYNCLINK_BOOL && value->value.boolean > 1) return SYNCLINK_ERR_RANGE;
        tlv.data = (const uint8_t *)&value->value;
        tlv.len = (uint8_t)field->size;
    }
    if (changed) {
        *changed = memcmp(dst, tlv.data, tlv.len) != 0 || (text && dst[tlv.len] != 0);
        if (!*changed) return tlv.len;
    }
    if (field->type < SYNCLINK_STRING) {
        sl_copy_bytes(dst, &tlv);
    } else {
        /* 输入可能是目标数组内的子串。 */
        memmove(dst, tlv.data, tlv.len);
        if (text) dst[tlv.len] = 0;
    }
    return tlv.len;
}

int synclink_send_value(synclink_t *sl, synclink_value_t value)
{
    if (!sl_ready(sl)) return SYNCLINK_ERR_ARGUMENT;
    if (sl->state.sending) return SYNCLINK_ERR_BUSY;
    const synclink_field_t *field = sl_find(sl, value.id, 0);
    if (!field) return SYNCLINK_ERR_NOT_FOUND;
    if (!(sl_access(&sl->state.cfg, field) & SYNCLINK_PUBLISH)) return SYNCLINK_ERR_ACCESS;
    int len = sl_assign(field, sl->storage->tx_size, &value, NULL);
    if (len < 0) return len;
    const sl_tlv_t tlv = {field->ptr, field->id, field->type, (uint8_t)len};
    const synclink_storage_t *storage = sl->storage;
    sl_write_tlv(storage->tx + storage->tx_offset, &tlv);
    return sl_send_data(sl, sl_tlv_size(tlv.len));
}
