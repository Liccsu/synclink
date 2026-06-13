/**
 * demo_loopback.c - 在 PC 上把"GD32 端"和"ESP32 端"用内存管道互连，跑通整条链路
 *
 * 不依赖真实硬件：两个 synclink 实例，A 的 write 进 a2b 管道、B 的 write 进 b2a 管道，
 * 主循环把管道里的字节 feed 给对端。演示:
 *   1. GD32 更新转速/温度/状态 -> 同步到 ESP32 镜像并打印。
 *   2. ESP32 下发"设置目标转速"命令 -> GD32 接受并回 ACK。
 */
#include "synclink.h"
#include <stdio.h>
#include <string.h>

/* ---- 字段 ID（两端一致） ---- */
enum { F_RPM = 1, F_TEMP = 2, F_RUNNING = 3, F_TARGET = 4, F_MODEL = 5 };

/* ---- 内存管道 ---- */
#define CAP 2048
typedef struct { uint8_t buf[CAP]; unsigned head, tail; } pipe_t;
static pipe_t a2b, b2a;
static uint32_t g_ms;

static uint16_t write_a2b(void *c, const uint8_t *d, uint16_t n)
{ unsigned i; (void)c; for (i=0;i<n;i++) a2b.buf[a2b.tail++ % CAP]=d[i]; return n; }
static uint16_t write_b2a(void *c, const uint8_t *d, uint16_t n)
{ unsigned i; (void)c; for (i=0;i<n;i++) b2a.buf[b2a.tail++ % CAP]=d[i]; return n; }
static uint32_t now_ms(void *c) { (void)c; return g_ms; }

static void pump(pipe_t *p, synclink_t *dst)
{ while (p->head != p->tail) { uint8_t b=p->buf[p->head++ % CAP]; synclink_feed(dst, &b, 1); } }

/* ---- GD32 端数据 ---- */
static struct {
    uint32_t rpm; float temp; uint8_t running; uint32_t target; char model[24];
} gd32;

/* ---- ESP32 端镜像 ---- */
static struct {
    uint32_t rpm; float temp; uint8_t running; uint32_t target; char model[24];
} esp;

static synclink_t link_gd32, link_esp;

/* GD32 收到设置命令的校验：超过 15000 拒绝 */
static synclink_ack_status_t gd32_on_command(synclink_t *sl, uint8_t id,
                                             synclink_dtype_t dt, const uint8_t *v, uint8_t len)
{
    (void)sl; (void)dt; (void)len;
    if (id == F_TARGET) {
        uint32_t val; memcpy(&val, v, 4);
        if (val > 15000) { printf("  [GD32] 拒绝目标转速 %u (超过上限)\n", val); return SYNCLINK_ACK_REJECTED; }
        printf("  [GD32] 接受目标转速设置 = %u\n", val);
    }
    return SYNCLINK_ACK_OK;
}

static void esp_on_data(synclink_t *sl, uint8_t id)
{
    (void)sl;
    if (id == F_RPM)  printf("  [ESP32] 收到 rpm = %u\n", esp.rpm);
    if (id == F_TEMP) printf("  [ESP32] 收到 temp = %.2f\n", (double)esp.temp);
}

static void esp_on_ack(synclink_t *sl, uint8_t seq, uint8_t status)
{ (void)sl; printf("  [ESP32] 命令 seq=%u 收到 ACK, status=%u\n", seq, status); }

int main(void)
{
    synclink_transport_t tg = { write_a2b, now_ms, NULL };
    synclink_transport_t te = { write_b2a, now_ms, NULL };
    synclink_config_t cg, ce;
    int seq;

    memset(&cg, 0, sizeof(cg)); cg.on_command = gd32_on_command;
    memset(&ce, 0, sizeof(ce)); ce.on_data = esp_on_data; ce.on_ack = esp_on_ack;
    memset(&gd32, 0, sizeof(gd32)); memset(&esp, 0, sizeof(esp));
    strcpy(gd32.model, "EBA-200");

    synclink_init(&link_gd32, &cg, &tg);
    synclink_init(&link_esp,  &ce, &te);

    /* GD32 端登记字段（数据源 + 可被设置的 target） */
    synclink_register_field(&link_gd32, F_RPM,     SYNCLINK_DT_U32,    &gd32.rpm, 0);
    synclink_register_field(&link_gd32, F_TEMP,    SYNCLINK_DT_F32,    &gd32.temp, 0);
    synclink_register_field(&link_gd32, F_RUNNING, SYNCLINK_DT_BOOL,   &gd32.running, 0);
    synclink_register_field(&link_gd32, F_TARGET,  SYNCLINK_DT_U32,    &gd32.target, 0);
    synclink_register_field(&link_gd32, F_MODEL,   SYNCLINK_DT_STRING, gd32.model, sizeof(gd32.model));

    /* ESP32 端登记同名字段（镜像） */
    synclink_register_field(&link_esp,  F_RPM,     SYNCLINK_DT_U32,    &esp.rpm, 0);
    synclink_register_field(&link_esp,  F_TEMP,    SYNCLINK_DT_F32,    &esp.temp, 0);
    synclink_register_field(&link_esp,  F_RUNNING, SYNCLINK_DT_BOOL,   &esp.running, 0);
    synclink_register_field(&link_esp,  F_TARGET,  SYNCLINK_DT_U32,    &esp.target, 0);
    synclink_register_field(&link_esp,  F_MODEL,   SYNCLINK_DT_STRING, esp.model, sizeof(esp.model));

    printf("== 1) GD32 全量同步到 ESP32 ==\n");
    gd32.rpm = 3000; gd32.temp = 23.5f; gd32.running = 1;
    synclink_send_all(&link_gd32);
    pump(&a2b, &link_esp);
    printf("  ESP32 镜像: rpm=%u temp=%.2f running=%u model=\"%s\"\n",
           esp.rpm, (double)esp.temp, esp.running, esp.model);

    printf("\n== 2) GD32 单字段变化同步 ==\n");
    gd32.rpm = 8500;
    synclink_send_field(&link_gd32, F_RPM);
    pump(&a2b, &link_esp);

    printf("\n== 3) ESP32 下发设置命令（合法）==\n");
    { uint32_t v = 12000; seq = synclink_send_command(&link_esp, F_TARGET, SYNCLINK_DT_U32, &v, 4); }
    printf("  [ESP32] 已发送命令 seq=%d, 在途=%u\n", seq, synclink_pending_count(&link_esp));
    pump(&b2a, &link_gd32);   /* GD32 收命令并回 ACK */
    pump(&a2b, &link_esp);    /* ESP32 收 ACK */
    printf("  GD32 target=%u, ESP32 在途命令=%u\n", gd32.target, synclink_pending_count(&link_esp));

    printf("\n== 4) ESP32 下发越界命令（被拒绝）==\n");
    { uint32_t v = 99999; synclink_send_command(&link_esp, F_TARGET, SYNCLINK_DT_U32, &v, 4); }
    pump(&b2a, &link_gd32);
    pump(&a2b, &link_esp);
    printf("  GD32 target 仍为 %u（未被越界值覆盖）\n", gd32.target);

    printf("\n== 5) 命令丢帧后重传 ==\n");
    a2b.head = a2b.tail = 0; b2a.head = b2a.tail = 0;
    { uint32_t v = 6000;
      /* 模拟丢帧：发命令后清空管道（首帧丢失） */
      seq = synclink_send_command(&link_esp, F_TARGET, SYNCLINK_DT_U32, &v, 4);
      b2a.head = b2a.tail; /* 丢掉首发 */
      printf("  首发丢失，在途=%u\n", synclink_pending_count(&link_esp));
      g_ms += SYNCLINK_CMD_ACK_TIMEOUT_MS + 1;
      synclink_poll(&link_esp);   /* 超时重传 */
      pump(&b2a, &link_gd32);     /* GD32 这次收到 */
      pump(&a2b, &link_esp);      /* ESP32 收 ACK */
      printf("  重传后 GD32 target=%u, 在途=%u\n", gd32.target, synclink_pending_count(&link_esp));
    }

    printf("\n演示完成。\n");
    (void)seq;
    return 0;
}
