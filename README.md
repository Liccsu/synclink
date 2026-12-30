# SyncLink 3

SyncLink 是一个轻量的 C99 字节流通信库，用于同步变量和发送有应答的命令。每条点对点链路独立收发，可共用一张字段表。无需堆分配、后台线程或特定硬件驱动。

- **只有一个对端**时，用一行 `SYNCLINK_DEFINE(link)` 声明实例，按默认值运行。
- **有多个对端**时，每条物理链路各用一个实例。可选的管理层能代为发布、合并变更、轮询重传和监测在线状态。
- **内存或时延有特别要求**时，只调整对应实例的容量或重传策略。已有实例的缓冲大小不受影响。

[最小回环](examples/quickstart.c) · [多链路示例](examples/multi_link.c) · [平台接入示例](examples/README.md) · [多链路指南](docs/multi-link.md) · [接入与排错](docs/porting.md) · [协议](docs/protocol.md) · [内存与性能](docs/performance.md)

## 先运行示例

只需 C 编译器。成功时输出 `value = 3000`。

```sh
cc -std=c99 -Os -Isrc src/*.c examples/quickstart.c -o quickstart
./quickstart
```

用 CMake 跑全部示例和测试。`multi_link` 展示同一个读数发给两个对端，而阈值只对其中一个开放。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/multi_link
```

## 接入一条链路

```cmake
add_subdirectory(synclink)
target_link_libraries(my_app PRIVATE synclink::synclink)
```

手动构建时，加入 `src/` 头文件路径及其中的 C 文件。单链路可以直接省去 `synclink_manager.c`。

下面的代码允许发布字段 1 并接收字段 2。让对端用相同的 ID 和类型、相反的发布与订阅权限即可。`write` 负责把帧交给你的传输层。

```c
#include "synclink.h"

SYNCLINK_DEFINE(channel);
static uint32_t local_value, remote_value;
static const synclink_field_t fields[] = {
    SYNCLINK_FIELD(1, SYNCLINK_U32, local_value,  SYNCLINK_PUBLISH),
    SYNCLINK_FIELD(2, SYNCLINK_U32, remote_value, SYNCLINK_SUBSCRIBE)
};

int channel_init(synclink_write_fn write, void *context)
{
    synclink_config_t cfg = {
        SYNCLINK_FIELDS(fields), .write = write, .user = context
    };
    return synclink_init(&channel, &cfg);
}

int publish_value(uint32_t value)
{
    local_value = value;
    return synclink_send_field(&channel, 1);
}

int receive_bytes(const uint8_t *data, size_t len)
{
    return synclink_feed(&channel, data, len);
}
```

- `write(user, data, len)` 在返回前消费或复制整帧，返回实际写入字节数。纯订阅端可以省略它。
- `synclink_feed` 接受单字节、任意分片和连续多帧。校验通过后才写回变量。可以配置 `on_update` 接收通知。
- `synclink_send_all` 将所有允许发布的字段合为一帧。`synclink_send_fields` 发送指定的一组字段。单帧装不下时返回 `SYNCLINK_ERR_OVERFLOW`，不会输出半帧。
- 状态码 `SYNCLINK_OK` 表示成功。出错时可用 `synclink_strerror(rc)` 获取原因。

## 需要可靠命令时

接收方把可写字段标为 `SYNCLINK_WRITABLE`，提供 `write` 以回复 ACK。业务约束放进 `accept_command`。需要校验的字段应避免同时开放 `SUBSCRIBE`，以免 DATA 直接改写它。

发送方配置 `write`、`now_ms` 和结果回调 `on_result`。用 `synclink_send_command(&channel, synclink_u32(7, 42), NULL)` 请求对端将字段 7 设为 42，周期调用 `synclink_poll(&channel)`。只收发 DATA 或只接收命令的链路无需时钟和轮询。

默认等待 ACK 200 ms，最多发送 4 次，包含首发。想缩短等待时间只需设置 `.ack_timeout_ms = 50`。设置 `.max_attempts = 1` 可保留 ACK 并关闭重传。两项都能单独省略。

首发成功只表示帧已交给传输层。最终结果由 `on_result` 通知。**超时仍有可能已经执行**，请先回读实际状态。参见[丢失 ACK 的双端示例](examples/demo_loopback.c)和[去重边界](docs/protocol.md)。

## 按需调整容量

下面各行都能独立声明一条链路。宏自带 `static`，使用整数常量分配资源。初始化和收发 API 完全相同。

```c
SYNCLINK_DEFINE(normal);                      /* 默认双向 */
SYNCLINK_DEFINE_SIZED(bulk, 512, 256);         /* 只调整发送、接收正文容量 */
SYNCLINK_DEFINE_DATA(output, 64, 0);           /* 单向发布，无接收和命令缓存 */
SYNCLINK_DEFINE_CUSTOM(compact, 64, 64, 24, 1, 4); /* 单值 24、在途 1、去重 4 */
```

可用 `synclink_ram_size(&normal)` 估算实例连同缓冲的 RAM 开销。在 32 位目标的测量中，默认实例及其缓冲共 484 字节。纯数据链路的收发正文各为 64 字节时共 210 字节。发送缓冲常驻，批量发送的栈开销不随容量增长。详见[内存预算与复测方法](docs/performance.md)。

## 需要同时管理多条链路时

只需独立通信就分别调用各实例的 `synclink_feed` 和发送函数。需要统一管理时，再包含 `synclink_manager.h` 并将已初始化的实例登记到一组 `synclink_peer_t` 中。

| 操作 | 调用 |
| --- | --- |
| 将输入送到对应来源，更新在线状态 | `synclink_peer_feed(&peers[i], data, len)` |
| 立即向允许发布的链路发送字段 1 | `synclink_publish(&manager, 1)` |
| 全量发布，按每条链路的容量分帧 | `synclink_publish_all(&manager)` |
| 值改变时标记，合并重复修改 | `synclink_mark_changed(&manager, 1)` |
| 周期处理命令重传、待发字段、在线超时和心跳 | `synclink_process(&manager)` |

管理层没有自己的线程。它管理彼此独立的字节流，不提供共享总线的寻址或仲裁。完整接法见[多链路指南](docs/multi-link.md)。

## 版本与许可证

库 API 为 3.0。请用声明宏为实例绑定缓冲，`synclink_t` 变量本身不含数据区。线上帧格式仍为[协议第 2 版](docs/protocol.md)，双方应核对字段权限、最大帧长和命令窗口。

SyncLink 采用 [MIT + NO CLAUDE 许可证（MITNC-1.0）](LICENSE)。除第 2 条列明的 Anthropic 及相关主体外，使用者可在遵守许可条件的前提下使用、修改、分发和商用本项目。再分发时请保留版权声明和许可文本，并遵守第 2 条对衍生作品的限制。
