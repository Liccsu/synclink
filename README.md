# SyncLink 2

在两块 MCU 之间通过串口同步变量、发送设置命令。核心是 C99 静态库，无堆分配、无后台线程，不依赖 HAL 或操作系统。仓库包含可在电脑上运行的 GD32 与 ESP32-S3 双端示例。

**v2 需要两端一起升级。** 字段表、函数接口和线上帧格式均已改变，不能与旧版混用。

[最小示例](examples/quickstart.c) · [双端演示](examples/demo_loopback.c) · [移植与排错](docs/porting.md) · [协议与测试向量](docs/protocol.md) · [资源与性能](docs/performance.md)

## 先跑通一次

有 C 编译器就可以跑最小回环。成功时输出 `rpm = 3000`。

```sh
cc -std=c99 -Os -Isrc src/*.c examples/quickstart.c -o quickstart
./quickstart
```

用 CMake 跑完整演示和测试（以下命令推荐 CMake 3.20 及以上）。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/demo_loopback
```

演示会丢掉第一个 ACK，发送端超时后重发。接收端只应用一次设置，再拒绝越界请求，最终打印 `ESP32 target = 12000, applied 1 time(s)`。使用 Visual Studio 时给构建命令加 `--config Release`，测试加 `-C Release`，可执行文件在 `build/Release/`。

## 接到自己的项目

将本仓库作为子目录引入。默认只编译库，不改变父工程的编译选项。

```cmake
add_subdirectory(synclink)
target_link_libraries(my_firmware PRIVATE synclink::synclink)
```

也可以把 `src/` 中的全部 `.c` 加入工程，将 `src/` 加入头文件搜索路径。应用只需包含 `synclink.h`。ESP-IDF 组件、安装包和裸机接法见[移植指南](docs/porting.md)。

### 1. 声明字段

两端约定 ID 和类型，变量名可以不同。传入变量或数组本身，库自动取地址和容量。表和变量要在链路使用期间一直有效，推荐静态存储。

```c
#include "synclink.h"

static synclink_t device_link;
static uint32_t rpm, target;
static char model[24] = "EBA-200";

static const synclink_field_t fields[] = {
    SYNCLINK_FIELD(1, SYNCLINK_U32,    rpm,    SYNCLINK_PUBLISH),
    SYNCLINK_FIELD(2, SYNCLINK_STRING, model,  SYNCLINK_PUBLISH),
    SYNCLINK_FIELD(3, SYNCLINK_U32,    target, SYNCLINK_PUBLISH | SYNCLINK_WRITABLE)
};
```

| 权限 | 本端行为 |
| --- | --- |
| `SYNCLINK_PUBLISH` | 允许将当前值打包进 DATA |
| `SYNCLINK_SUBSCRIBE` | 允许对端通过 DATA 更新本地镜像 |
| `SYNCLINK_WRITABLE` | 允许对端通过 CMD 请求修改，支持业务校验 |

镜像端将对应字段声明为 `SYNCLINK_SUBSCRIBE`。受业务校验保护的设置值只开放 `WRITABLE` 接收命令，避免 DATA 绕过校验。示例在[同一份表](examples/centrifuge.h)中维护两端 ID 和类型。

### 2. 初始化并收发

```c
static bool accept_target(void *user, const synclink_command_t *cmd)
{
    (void)user;
    return cmd->id == 3 && cmd->type == SYNCLINK_U32 && cmd->value.u32 <= 15000;
}

int device_init(synclink_write_fn uart_write, void *uart)
{
    synclink_config_t cfg = {
        .fields = fields,
        .field_count = SYNCLINK_COUNT_OF(fields),
        .write = uart_write,
        .user = uart,
        .accept_command = accept_target
    };
    return synclink_init(&device_link, &cfg);
}
```

- `write(user, data, len)` 在返回前消费或复制整帧，返回实际写入字节数。只接收 DATA 的一端可省略它。
- 收到串口数据就调用 `synclink_feed(&device_link, data, len)`，单字节、任意分片、多帧均可。一次调用会消费全部输入，返回第一处错误。
- 调用 `synclink_send_all(&device_link)` 发布全部可发送字段。调用 `synclink_send_field(&device_link, 1)` 只发转速。选几个字段合成一帧可用 [synclink_send_fields](examples/example_gd32.c)。
- 每个实例由一个任务串行驱动。中断或 DMA 负责收字节，任务负责调用库。回调均同步执行。
- 检查返回值，成功为 `SYNCLINK_OK`，负值可传给 `synclink_strerror(rc)` 获取原因。

### 3. 需要命令时再加时钟

命令发起端配置 `write`、`now_ms` 和 `on_result`，周期调用 `synclink_poll`。仅发布、订阅数据或被动处理命令的设备不需要时钟和轮询。

```c
uint32_t request;
int rc = synclink_send_command(&client, synclink_u32(3, 12000), &request);
```

返回成功表示首帧已交给传输层。最终结果由 `on_result(user, request, id, status)` 通知。若不跟踪请求号，最后一个参数可传 `NULL`。完整调用顺序见[双端演示](examples/demo_loopback.c)。

默认每 200 ms 超时重传一次，最多重传 3 次。ACK 丢失时接收端重放处理结果。**超时仍有可能已经执行**，请读取设备实际状态后再决定是否发新请求。两端重启、序号和去重边界见[协议说明](docs/protocol.md)。

## 选用合适的资源配置

在 Cortex-M4 上，默认 `synclink_t` 为 1,004 字节。仅同步数据、收发正文各 64 字节时可降到 108 字节。以下配置从库中裁掉命令发送、重传和命令接收逻辑。

```sh
cmake -S . -B build-data -DSYNCLINK_MAX_PENDING=0 -DSYNCLINK_ENABLE_CMD_RX=OFF \
  -DSYNCLINK_TX_PAYLOAD_SIZE=64 -DSYNCLINK_RX_PAYLOAD_SIZE=64 -DSYNCLINK_MAX_VALUE_SIZE=24
cmake --build build-data
ctest --test-dir build-data --output-on-failure
```

自定义容量时，默认只运行适配当前配置的边界测试。所有编译单元必须使用同一份配置。可选项、栈预算和测量方法见[资源与性能](docs/performance.md)。

## 许可证

SyncLink 采用 [MIT + NO CLAUDE 许可证（MITNC-1.0）](LICENSE)。除第 2 条列明的 Anthropic 及相关主体外，使用者可在遵守许可条件的前提下使用、修改、分发和商用本项目。再分发时请保留版权声明和许可文本，并遵守第 2 条对衍生作品的限制。
