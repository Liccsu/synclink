#include "synclink.h"

/* 单独编译，未使用错误文本的固件可省去字符串常量。 */
const char *synclink_strerror(int status)
{
    switch (status) {
    case SYNCLINK_OK:            return "OK";
    case SYNCLINK_ERR_NOT_FOUND: return "unknown field ID";
    case SYNCLINK_ERR_TYPE:      return "unsupported type or wrong field width";
    case SYNCLINK_ERR_ACCESS:    return "field access denied";
    case SYNCLINK_ERR_REJECTED:  return "command rejected";
    case SYNCLINK_ERR_STALE:     return "stale command";
    case SYNCLINK_ERR_RANGE:     return "invalid value or field capacity";
    case SYNCLINK_ERR_ARGUMENT:  return "invalid argument or missing write callback";
    case SYNCLINK_ERR_DUP_ID:    return "duplicate field ID";
    case SYNCLINK_ERR_OVERFLOW:  return "frame exceeds buffer capacity";
    case SYNCLINK_ERR_TX:        return "transport short write";
    case SYNCLINK_ERR_FULL:      return "command window full";
    case SYNCLINK_ERR_TIMEOUT:   return "ACK timeout";
    case SYNCLINK_ERR_FRAME:     return "malformed frame";
    case SYNCLINK_ERR_CRC:       return "CRC mismatch";
    case SYNCLINK_ERR_CLOCK:     return "missing now_ms callback";
    case SYNCLINK_ERR_DISABLED:  return "feature disabled for this link or build";
    case SYNCLINK_ERR_BUSY:      return "operation already in progress";
    case SYNCLINK_ERR_DUP_LINK:  return "duplicate link";
    default:                     return "unknown status";
    }
}
