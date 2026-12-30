/* 复用两个板端示例，以内存队列模拟串口和 ACK 丢失。 */
#include "centrifuge.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t data[1024];
    size_t used;
    uint32_t now;
    unsigned accepted;
    unsigned results;
    int status;
} port_t;

static size_t queue_write(void *user, const uint8_t *data, size_t len)
{
    port_t *port = user;
    if (len > sizeof(port->data) - port->used) {
        return 0;
    }
    memcpy(port->data + port->used, data, len);
    port->used += len;
    return len;
}

static int pump(port_t *port, synclink_t *peer)
{
    int rc = synclink_feed(peer, port->data, port->used);
    port->used = 0;
    return rc;
}

static uint32_t now_ms(void *user)
{
    return ((port_t *)user)->now;
}

static void updated(void *user, uint8_t id)
{
    if (id == FIELD_TARGET_RPM) {
        ++((port_t *)user)->accepted;
        printf("GD32 applied target = %" PRIu32 "\n", gd32_state.target_rpm);
    }
}

static void result(void *user, uint32_t request, uint8_t id, int status)
{
    port_t *port = user;
    ++port->results;
    port->status = status;
    printf("ESP32 request %" PRIu32 " field %u: %s\n", request, (unsigned)id,
           synclink_strerror(status));
}

#define TRY(expr) do {                                                       \
    int rc = (expr);                                                         \
    if (rc != SYNCLINK_OK) {                                                 \
        fprintf(stderr, "%s: %s\n", #expr, synclink_strerror(rc));             \
        return 1;                                                            \
    }                                                                        \
} while (0)

int main(void)
{
    SYNCLINK_DEFINE_CUSTOM(gd32, 64, 16, 24, 0, 4);
    SYNCLINK_DEFINE_CUSTOM(esp32, 0, 64, 24, 1, 0);
    static port_t device, client;
    synclink_config_t gd_io = {.write = queue_write, .user = &device, .on_update = updated};
    synclink_config_t esp_io = {
        .write = queue_write, .user = &client, .now_ms = now_ms, .on_result = result,
        .peer_window = 4
    };
    TRY(gd32_setup(&gd32, gd_io));
    TRY(esp32_setup(&esp32, esp_io));

    gd32_state.rpm = 3000;
    gd32_state.temperature = 23.5f;
    gd32_state.running = 1;
    TRY(synclink_send_all(&gd32));
    TRY(pump(&device, &esp32));
    printf("ESP32 %s: %" PRIu32 " rpm, %.1f C\n", esp32_mirror.model,
           esp32_mirror.rpm, (double)esp32_mirror.temperature);

    gd32_state.rpm = 8500;
    TRY(gd32_publish_fast(&gd32));
    TRY(pump(&device, &esp32));
    if (esp32_mirror.rpm != 8500) return 1;

    TRY(esp32_set_target_rpm(&esp32, 12000, NULL));
    TRY(pump(&client, &gd32));
    puts("Dropping first ACK, waiting for retry...");
    device.used = 0;
    client.now += SYNCLINK_CMD_ACK_TIMEOUT_MS;
    TRY(synclink_poll(&esp32));
    TRY(pump(&client, &gd32));
    TRY(pump(&device, &esp32));
    if (client.results != 1 || client.status != SYNCLINK_OK || device.accepted != 1) return 1;

    TRY(esp32_set_target_rpm(&esp32, 99999, NULL));
    TRY(pump(&client, &gd32));
    TRY(pump(&device, &esp32));
    if (client.results != 2 || client.status != SYNCLINK_ERR_REJECTED) return 1;

    /* ACK 只说明命令结果，镜像通过 DATA 同步。 */
    TRY(synclink_send_field(&gd32, FIELD_TARGET_RPM));
    TRY(pump(&device, &esp32));
    printf("ESP32 target = %" PRIu32 ", applied %u time(s)\n",
           esp32_mirror.target_rpm, device.accepted);
    return esp32_mirror.target_rpm != 12000 || device.accepted != 1 ||
           synclink_pending_count(&esp32) != 0;
}
