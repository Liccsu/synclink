/**
 * example_esp32.c - ESP32-S3 端集成示例（数据镜像 + 命令发起方）
 *
 * 演示如何把 synclink 接到 ESP32-S3 工程：
 *   - 登记与 GD32 同名的字段作为本地镜像，feed 收到 DATA 时自动写回。
 *   - 通过 synclink_send_command 下发设置命令，靠 ACK + 重传保证可靠送达。
 *
 * 平台相关部分用 TODO 标出，移植时替换为 ESP-IDF 的 uart_write_bytes / esp_timer。
 */
#include "synclink.h"
#include <string.h>

/* 与 GD32 端约定一致的字段 ID */
enum {
    FIELD_RPM        = 1,
    FIELD_TEMP       = 2,
    FIELD_RUNNING    = 3,
    FIELD_TARGET_RPM = 4,
    FIELD_MODEL      = 5
};

/* 本地镜像：跟随 GD32 实时更新 */
typedef struct {
    uint32_t rpm;
    float    temperature;
    uint8_t  running;
    uint32_t target_rpm;
    char     model[24];
} mirror_t;

static mirror_t   g_mirror;
static synclink_t g_link;

/* ---- 传输层：移植时替换为 ESP-IDF UART/时钟 ---- */
static uint16_t esp32_uart_write(void *ctx, const uint8_t *data, uint16_t len)
{
    (void)ctx;
    /* TODO(移植): uart_write_bytes(UART_NUM_1, (const char*)data, len);
       返回实际写出的字节数。桩实现假装成功。 */
    (void)data;
    return len;
}

static uint32_t esp32_now_ms(void *ctx)
{
    (void)ctx;
    /* TODO(移植): return (uint32_t)(esp_timer_get_time() / 1000); */
    return 0;
}

/* ---- 回调 ---- */
static void on_data(synclink_t *sl, uint8_t id)
{
    (void)sl;
    /* DATA 已写入镜像，这里可触发 UI 刷新 / 上报云端 */
    (void)id;
}

static void on_ack(synclink_t *sl, uint8_t seq, uint8_t status)
{
    (void)sl; (void)seq;
    /* status == SYNCLINK_ACK_OK 表示命令被 GD32 接受 */
    (void)status;
}

static void on_cmd_fail(synclink_t *sl, uint8_t seq)
{
    (void)sl; (void)seq;
    /* 重传耗尽仍失败：可记录日志 / 提示用户链路异常 */
}

/* ESP32 UART RX 任务/中断里调用 */
void esp32_uart_rx(const uint8_t *data, uint16_t len)
{
    synclink_feed(&g_link, data, len);
}

void esp32_setup(void)
{
    synclink_transport_t transport = { esp32_uart_write, esp32_now_ms, NULL };
    synclink_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.on_data     = on_data;
    cfg.on_ack      = on_ack;
    cfg.on_cmd_fail = on_cmd_fail;

    memset(&g_mirror, 0, sizeof(g_mirror));

    synclink_init(&g_link, &cfg, &transport);
    synclink_register_field(&g_link, FIELD_RPM,        SYNCLINK_DT_U32,    &g_mirror.rpm, 0);
    synclink_register_field(&g_link, FIELD_TEMP,       SYNCLINK_DT_F32,    &g_mirror.temperature, 0);
    synclink_register_field(&g_link, FIELD_RUNNING,    SYNCLINK_DT_BOOL,   &g_mirror.running, 0);
    synclink_register_field(&g_link, FIELD_TARGET_RPM, SYNCLINK_DT_U32,    &g_mirror.target_rpm, 0);
    synclink_register_field(&g_link, FIELD_MODEL,      SYNCLINK_DT_STRING, g_mirror.model, sizeof(g_mirror.model));
}

/* 用户操作：下发目标转速设置命令 */
int esp32_set_target_rpm(uint32_t rpm)
{
    return synclink_send_command(&g_link, FIELD_TARGET_RPM,
                                 SYNCLINK_DT_U32, &rpm, sizeof(rpm));
}

/* 主循环/定时器里周期调用，驱动命令重传 */
void esp32_loop_tick(void)
{
    synclink_poll(&g_link);
}

/* 供 demo 复用的访问器 */
synclink_t *esp32_link(void)   { return &g_link; }
mirror_t   *esp32_mirror(void) { return &g_mirror; }
