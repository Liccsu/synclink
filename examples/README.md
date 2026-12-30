# 运行示例和平台接入

[首页](../README.md) · [收发约定](../docs/porting.md) · [多链路配置](../docs/multi-link.md)

## 主机回环

在仓库根目录构建。下面四个示例都能在主机上运行，无需连接外设。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/quickstart
./build/batch
./build/demo_loopback
./build/multi_link
```

多配置生成器请在构建时加 `--config Release`，程序通常在 `build/Release/`。

| 程序 | 可以观察的行为 |
| --- | --- |
| [quickstart](quickstart.c) | 用共享字段声明同步一个整数，输出 `value = 3000`。 |
| [batch](batch.c) | 单链路在一轮内连续更新两个字段，只发一帧。连续刷新空批次不会重复发送。 |
| [demo_loopback](demo_loopback.c) | GD32 与 ESP32-S3 共用[离心机字段表](centrifuge.h)。模拟丢失首次 ACK、重发同一命令、拒绝越界设置和回读同步。 |
| [multi_link](multi_link.c) | 一条单向链路只发布读数，另一条双向链路还接收设置命令。演示合并变更、按权限发布和离线监测。 |

## 两个串口或不同类型的物理链路

替换 [multi_link.c](multi_link.c) 中的 `enqueue` 即可接入实际驱动。可以给每个串口一个独立的队列，在 `user` 中传入对应句柄。也可以为 UART 和 USB CDC 分别提供写回调。每个接收队列只调用对应实例的 `synclink_feed(&link, data, len)`，保留任意分片和字节 0。

## ESP-IDF 组件

在项目顶层的 `CMakeLists.txt` 中，在引入 ESP-IDF 的 `project.cmake` 和调用 `project()` 之前添加下列语句。将路径调整为 SyncLink 仓库的实际位置。

```cmake
list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/synclink/examples/esp-idf")
```

应用组件声明 `REQUIRES synclink`。适配文件位于 [esp-idf/synclink/CMakeLists.txt](esp-idf/synclink/CMakeLists.txt)。组件只注册通用库源文件，不会把示例业务和主机程序加入固件。

在已安装 UART 驱动的前提下，写回调和时钟可以这样实现。

```c
#include "synclink.h"
#include "driver/uart.h"
#include "esp_timer.h"

typedef struct {
    uart_port_t port;
} uart_context_t;

static size_t write_uart(void *user, const uint8_t *data, size_t len)
{
    const uart_context_t *io = user;
    int n = uart_write_bytes(io->port, data, len);
    return n > 0 ? (size_t)n : 0;
}

static uint32_t now_ms(void *user)
{
    (void)user;
    return (uint32_t)(esp_timer_get_time() / 1000);
}
```

GD32 可在 SysTick 里累加无符号毫秒计数，读取时确保原子性。发送回调先把一整帧复制到 UART TX 队列，随后由 DMA 非阻塞发送。示例中的 `gd32_setup` 和 `esp32_setup` 接收配置，使用方负责初始化真实外设、引脚、波特率、收发缓冲区和超时。
