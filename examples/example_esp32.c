/* ESP32-S3：上层注入 UART 写、毫秒时钟和 on_result。
 * 在同一任务里调用 synclink_feed、esp32_set_target_rpm 和 synclink_poll。 */
#include "centrifuge.h"

centrifuge_t esp32_mirror;

static const synclink_field_t fields[] =
    CENTRIFUGE_FIELDS(esp32_mirror, SYNCLINK_SUBSCRIBE, SYNCLINK_SUBSCRIBE);

int esp32_setup(synclink_t *link, synclink_config_t io)
{
    io.send_commands = true;
    io.fields = fields;
    io.field_count = SYNCLINK_COUNT_OF(fields);
    return synclink_init(link, &io);
}

int esp32_set_target_rpm(synclink_t *link, uint32_t rpm, uint32_t *request)
{
    return synclink_send_command(link, SL_VALUE(FIELD_TARGET_RPM, rpm), request);
}
