/**
 * example_gd32.c - GD32 端集成示例（数据源 + 命令接收方）
 *
 * 演示如何把 synclink 接到 GD32 工程：
 *   - 登记离心机运行数据字段，通过 synclink_send_* 同步给 ESP32。
 *   - 登记可被设置的字段并实现 on_command 回调，处理 ESP32 下发的命令。
 *
 * 平台相关部分（UART 发送、毫秒时钟、串口接收中断）用注释标出 TODO，
 * 移植时替换为真实 GD32 HAL 调用即可。本文件不含任何硬件依赖，可在 PC 编译。
 */
#include "synclink.h"
#include <string.h>

/* ---- 离心机运行数据（GD32 上的真实变量，由控制逻辑更新） ---- */
typedef struct {
    uint32_t rpm;          /* 当前转速 */
    float    temperature;  /* 腔体温度 */
    uint8_t  running;      /* 运行状态 0/1 */
    uint32_t target_rpm;   /* 目标转速（可被 ESP32 设置） */
    char     model[24];    /* 设备型号字符串 */
} centrifuge_state_t;

/* 字段 ID 约定（两端必须一致） */
enum {
    FIELD_RPM        = 1,
    FIELD_TEMP       = 2,
    FIELD_RUNNING    = 3,
    FIELD_TARGET_RPM = 4,
    FIELD_MODEL      = 5
};

static centrifuge_state_t g_state;
static synclink_t         g_link;

/* ---- 传输层：移植时替换为 GD32 UART/时钟 ---- */
static uint16_t gd32_uart_write(void *ctx, const uint8_t *data, uint16_t len)
{
    (void)ctx;
    /* TODO(移植): 把 data[0..len-1] 通过 USART 发出（DMA 或逐字节）。
       例: for (i=0;i<len;i++) usart_data_transmit(USART0, data[i]); 等待 TC。
       返回实际发出的字节数。这里桩实现假装全部成功。 */
    (void)data;
    return len;
}

static uint32_t gd32_now_ms(void *ctx)
{
    (void)ctx;
    /* TODO(移植): 返回 SysTick 维护的毫秒计数。 */
    return 0;
}

/* ---- 命令处理：ESP32 下发设置时被调用 ---- */
static synclink_ack_status_t on_command(synclink_t *sl, uint8_t id,
                                        synclink_dtype_t dtype,
                                        const uint8_t *value, uint8_t len)
{
    (void)sl; (void)dtype; (void)len;
    if (id == FIELD_TARGET_RPM) {
        uint32_t v;
        memcpy(&v, value, sizeof(v));
        if (v > 15000) {           /* 业务校验：超过上限则拒绝 */
            return SYNCLINK_ACK_REJECTED;
        }
        /* 返回 OK，内部会自动把值写入 g_state.target_rpm */
        return SYNCLINK_ACK_OK;
    }
    return SYNCLINK_ACK_OK;
}

/* ---- 串口接收：在 GD32 的 UART RX 中断里调用 ---- */
void gd32_uart_rx_isr(uint8_t byte)
{
    /* TODO(移植): 在 USART RX 中断中，取出收到的字节调用本函数。 */
    synclink_feed(&g_link, &byte, 1);
}

void gd32_setup(void)
{
    synclink_transport_t transport = { gd32_uart_write, gd32_now_ms, NULL };
    synclink_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.on_command = on_command;

    memset(&g_state, 0, sizeof(g_state));
    strcpy(g_state.model, "EBA-200");

    synclink_init(&g_link, &cfg, &transport);
    synclink_register_field(&g_link, FIELD_RPM,        SYNCLINK_DT_U32,    &g_state.rpm, 0);
    synclink_register_field(&g_link, FIELD_TEMP,       SYNCLINK_DT_F32,    &g_state.temperature, 0);
    synclink_register_field(&g_link, FIELD_RUNNING,    SYNCLINK_DT_BOOL,   &g_state.running, 0);
    synclink_register_field(&g_link, FIELD_TARGET_RPM, SYNCLINK_DT_U32,    &g_state.target_rpm, 0);
    synclink_register_field(&g_link, FIELD_MODEL,      SYNCLINK_DT_STRING, g_state.model, sizeof(g_state.model));
}

/* 主循环里周期调用：手动触发同步 + 驱动重传 */
void gd32_loop_tick(void)
{
    /* 业务逻辑更新 g_state.rpm / temperature ... 之后手动同步变化的字段 */
    synclink_send_field(&g_link, FIELD_RPM);
    synclink_send_field(&g_link, FIELD_TEMP);

    /* 低频全量心跳（如每秒一次），兜底防丢帧 */
    /* synclink_send_all(&g_link); */

    synclink_poll(&g_link); /* GD32 一般不发命令，poll 可省；保留以示通用 */
}

/* 供 demo 复用的访问器 */
synclink_t *gd32_link(void)        { return &g_link; }
centrifuge_state_t *gd32_state(void) { return &g_state; }
