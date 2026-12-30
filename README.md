# SyncLink 4

SyncLink 是一个 C99 点对点字节流通信库。两端约定字段的 ID 和类型，库负责组帧、校验、写回变量，以及需要确认时的命令重传和去重。每条链路独立运行，无堆分配、后台线程或硬件驱动依赖。

[最小回环](examples/quickstart.c) · [字段与批处理](docs/fields.md) · [多链路](docs/multi-link.md) · [接入与排错](docs/porting.md) · [内存与性能](docs/performance.md) · [协议](docs/protocol.md) · [离线工具](tools/studio/README.md)

## 先试一次

在仓库根目录编译运行。回环示例把一个整数从发布端传到订阅端，成功时输出 `value = 3000`。

```sh
cc -std=c99 -Os -Isrc src/*.c examples/quickstart.c -o quickstart
./quickstart
```

也可以下载仓库后直接用浏览器打开 [tools/studio/index.html](tools/studio/index.html)。选择每个字段的传输方向，**SyncLink Studio** 会估算两端 RAM、检查配置并生成共享头文件和两端 C99 源码。也能离线解析十六进制帧。固件和库的构建无须安装这个工具。

## 一条链路怎么接

将 `src/` 加入头文件路径，编译其中的 C 文件。CMake 工程可直接使用以下两行。

```cmake
add_subdirectory(synclink)
target_link_libraries(my_app PRIVATE synclink::synclink)
```

**第一步，双方共用一份字段定义**。把下面的代码保存为 `fields.h`。字段 ID 可以使用 0 到 255。

```c
#ifndef MY_FIELDS_H
#define MY_FIELDS_H
#include "synclink_schema.h"

SL_FIELD(LEVEL, 1, U32);
#endif
```

**第二步，发布端提供写回调**。先调用 `start_sender`，成功后调用 `set_level(3000)` 就会更新本地变量并发布。写回调由应用提供，在返回前消费或复制整帧并返回实际写入的字节数。

```c
#include "fields.h"

SYNCLINK_DEFINE_PUBLISHER(sender, 6);
static LEVEL_t level;
static const synclink_field_t fields[] = { SL_BIND(LEVEL, level, SYNCLINK_PUBLISH) };

int start_sender(synclink_write_fn write, void *user)
{
    return synclink_open(&sender, fields, write, user);
}

int set_level(LEVEL_t next)
{
    return synclink_send(&sender, LEVEL, next);
}
```

**第三步，订阅端把收到的字节交给库**。成功初始化后，`receive_bytes` 可以接收单字节、分片或连续多帧。通过整帧校验后，`level` 会自动更新。

```c
#include "fields.h"

SYNCLINK_DEFINE_SUBSCRIBER(receiver, 6);
static LEVEL_t level;
static const synclink_field_t fields[] = { SL_BIND(LEVEL, level, SYNCLINK_SUBSCRIBE) };

int start_receiver(void)
{
    return synclink_listen(&receiver, fields);
}

int receive_bytes(const uint8_t *data, size_t len)
{
    return synclink_feed(&receiver, data, len);
}
```

这里的 6 是正文容量，包含 2 字节字段头和 4 字节整数。**不想算容量时，两端都可直接用 `SYNCLINK_DEFINE(name)`**。纯数据同步无须时钟或轮询。函数成功返回 `SYNCLINK_OK`，出错时用 `synclink_strerror(rc)` 查看原因。

C11 工程还可以直接写 `SL_PUBLISH(1, level)` 或 `SL_SUBSCRIBE(1, level)`，由编译器推导类型。详见[字段声明与类型检查](docs/fields.md)。

## 按需增加功能

| 需求 | 推荐入口 |
| --- | --- |
| 两端都要收发数据 | `SYNCLINK_DEFINE_DATA(link, 64, 64)`，同一张表中分别声明发布和订阅字段 |
| 既要传数据又要发命令 | `SYNCLINK_DEFINE(link)`，小容量可用 `SYNCLINK_DEFINE_SMALL(link)` |
| 想知道为什么初始化失败 | [`synclink_check`](docs/porting.md#配置预检) 给出问题字段、检查项、所需值和当前值 |
| 在一帧里同步多个字段 | `synclink_send_all` 或 `synclink_send_fields`。装不下时返回错误，整帧不发送 |
| 高频变化只需要最终值 | [`synclink_queue` 和 `synclink_flush`](docs/fields.md#单链路合并变更) 按容量自动合帧和分帧 |
| 需要明确的执行结果 | [`synclink_send_command` 和 `synclink_poll`](docs/fields.md#发送带应答的命令)，通过 `on_result` 收到 ACK 或超时 |
| 连接多个对端 | 每路一个实例，按来源调用同一个 `synclink_feed`。可选[管理层](docs/multi-link.md)支持按权限分发、合并、心跳和在线监测 |

在实测的两种 32 位目标上，示例发布端占 **56 B**，订阅端 **54 B**，收发正文各 64 B 的纯数据实例 **182 B**，紧凑双向命令实例 **267 B**，默认实例 **484 B**。这些数值包含实例和缓冲，另计业务变量、表、对齐与驱动队列。用 `synclink_ram_size(&link)` 核算当前构建，详见[容量与裁剪](docs/performance.md)。

## 构建与测试

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

[运行示例](examples/README.md)覆盖最小回环、单链路合并、丢失 ACK 后的重传和多链路权限隔离。更多接入方式见[手动编译、安装包与 C++ 调用](docs/porting.md)。

## 版本与许可证

库 API 为 4.0，使用 [第 2 版线上协议](docs/protocol.md)。升级时将库和调用方一起重新编译，按新版头文件接入。传输前核对双方的字段定义、权限、帧长和命令窗口。

SyncLink 采用 [MIT + NO CLAUDE 许可证（MITNC-1.0）](LICENSE)。除第 2 条列明的 Anthropic 及相关主体外，使用者可在遵守许可条件的前提下使用、修改、分发和商用本项目。再分发时请保留版权声明和许可文本，并遵守第 2 条对衍生作品的限制。
