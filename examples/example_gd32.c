/* GD32：在同一任务里处理 UART 接收队列并发布数据。ISR 只将字节入队。 */
#include "centrifuge.h"

centrifuge_t gd32_state = {.model = "EBA-200"};

static const synclink_field_t fields[] =
    CENTRIFUGE_FIELDS(gd32_state, SYNCLINK_PUBLISH, SYNCLINK_PUBLISH | SYNCLINK_WRITABLE);

static bool accept_target(void *user, const synclink_command_t *cmd)
{
    (void)user;
    /* 仅示范业务校验。实际设备还须由本机控制器检查联锁、工作模式等条件。 */
    return cmd->id == FIELD_TARGET_RPM && cmd->type == SYNCLINK_U32 &&
           cmd->value.u32 <= 15000;
}

int gd32_setup(synclink_t *link, synclink_config_t io)
{
    io.fields = fields;
    io.field_count = SYNCLINK_COUNT_OF(fields);
    io.accept_command = accept_target;
    return synclink_init(link, &io);
}

/* 高频数据合并发送。另可低频调用 synclink_send_all 补齐其它字段。 */
int gd32_publish_fast(synclink_t *link)
{
    static const uint8_t ids[] = {FIELD_RPM, FIELD_TEMP};
    return synclink_send_fields(link, ids, SYNCLINK_COUNT_OF(ids));
}
