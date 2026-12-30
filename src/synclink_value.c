#include "synclink_internal.h"

synclink_value_t synclink_bytes(uint8_t id, const void *data, size_t len)
{
    synclink_value_t cmd;
    cmd.id = id;
    cmd.type = SYNCLINK_BYTES;
    cmd.value.bytes.data = data;
    cmd.value.bytes.len = len;
    return cmd;
}

synclink_value_t synclink_string(uint8_t id, const char *value)
{
    synclink_value_t cmd = synclink_bytes(id, value, value ? strlen(value) : 0);
    cmd.type = SYNCLINK_STRING;
    return cmd;
}

int sl_value_tlv(const synclink_value_t *cmd, uint8_t limit, sl_tlv_t *tlv)
{
    tlv->id = cmd->id;
    tlv->type = cmd->type;
    if (cmd->type == SYNCLINK_STRING || cmd->type == SYNCLINK_BYTES) {
        size_t len = cmd->value.bytes.len;
        tlv->data = cmd->value.bytes.data;
        if (!tlv->data) {
            return SYNCLINK_ERR_ARGUMENT;
        }
        if (len > limit ||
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
