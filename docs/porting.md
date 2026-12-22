# 移植与排错

[返回首页](../README.md) · [协议](protocol.md) · [容量与性能](performance.md)

## 选一种接入方式

- **裸机、Keil、IAR 或 Makefile** 需要 C99、8 位字节、`stdint.h` 的定宽整数和常用 `string.h` 函数。编译 [src](../src) 中全部五个 C 文件，加入 `src` 头文件路径。C++ 调用方照常包含 `synclink.h`，库文件用 C 编译。
- **CMake 源码依赖** 使用首页的 `add_subdirectory` 和 `synclink::synclink`。在引入库之前设置容量变量。子项目和交叉编译默认不构建测试、演示或安装规则。
- **已安装的 CMake 包** 在库根目录执行下方命令，再在应用中使用 `find_package(synclink 2 CONFIG REQUIRED)` 和 `target_link_libraries(my_app PRIVATE synclink::synclink)`。配置应用时传 `-DCMAKE_PREFIX_PATH=/绝对路径/stage`。
- **ESP-IDF** 将仓库放入 `components/synclink/`。组件注册通过根目录 CMake 完成，使用它的组件添加 `REQUIRES synclink`。自定义宏要在整个工程一致生效，例如在项目 CMake 调用 `project(...)` 后使用 `idf_build_set_property(COMPILE_DEFINITIONS "SYNCLINK_MAX_PENDING=2" APPEND)`。

```sh
cmake -S . -B build-lib -DCMAKE_BUILD_TYPE=Release -DSYNCLINK_INSTALL=ON \
  -DSYNCLINK_BUILD_TESTS=OFF -DSYNCLINK_BUILD_EXAMPLES=OFF
cmake --build build-lib --config Release
cmake --install build-lib --config Release --prefix "$PWD/stage"
```

## UART 对接

每条点对点链路分配一个 `synclink_t`。初始化时复制配置、借用字段描述表。表内容及其引用的存储和 `user` 必须保持有效，运行时不要改表或移动实例。初始化失败时先修复配置再使用。

**发送** — `write` 同步接收完整帧。阻塞写完或复制到驱动队列后再返回。数据指针在返回后可能马上失效，不能直接交给异步 DMA。队列满时推荐整帧拒绝并返回 0。不要把负的驱动错误码强转成无符号长度。

以 ESP-IDF 为例，在已安装好 UART 驱动的前提下可这样实现两个回调。

```c
#include "synclink.h"
#include "driver/uart.h"
#include "esp_timer.h"

static size_t write_uart(void *user, const uint8_t *data, size_t len)
{
    (void)user;
    int n = uart_write_bytes(UART_NUM_1, data, len);
    return n > 0 ? (size_t)n : 0;
}

static uint32_t now_ms(void *user)
{
    (void)user;
    return (uint32_t)(esp_timer_get_time() / 1000);
}
```

GD32 可在 SysTick 里累加无符号毫秒计数，读取时确保原子性。发送回调先把一整帧复制到 UART TX 队列，随后由 DMA 非阻塞发送。示例中的 `gd32_setup` 和 `esp32_setup` 接收配置，使用方负责初始化真实外设、引脚、波特率、收发缓冲区和超时。

**接收** — 中断/DMA 只收集字节。单个任务依次取出连续片段并调用 `synclink_feed`。长度使用驱动实际读到的字节数，不能使用 `strlen`。环形缓冲区跨尾部时分两次喂入即可。检测到溢出、UART 硬件错误或主动清空队列时，可调用 `synclink_reset_rx` 丢弃未完成帧。正常分片之间不要重置。

**命令** — 发起端在同一任务中周期调用 `synclink_poll`。默认超时 200 ms，建议每 10–20 ms 调用一次，先处理已到达的 ACK。超时应覆盖排队、线速、对端处理及往返时间。时钟允许 32 位毫秒自然回绕，不能倒退。没有在途请求时 `poll` 不读时钟。接收方的 `feed` 会同步调用 `write` 发 ACK。

### 回调约定

| 回调 | 时机及约束 |
| --- | --- |
| `accept_command(user, cmd)` | 仅对有写权限且类型、长度合法的命令执行。返回 `true` 才写入。省略时默认接受有写权限的合法值。只做业务校验，避免外部副作用。 |
| `on_update(user, id)` | 整帧 DATA 所有订阅值都已写入，按本端表顺序逐个通知。CMD 成功写入后也会通知。值即使与原来相同也会通知。 |
| `on_result(user, request, id, status)` | 请求已从在途表移除时通知一次，结果可能是成功、对端拒绝或超时。直接内存回环时可能早于发送函数返回，优先使用回调参数里的请求号。 |

回调参数指向的临时数据仅在回调期间有效。一个实例不支持多线程并发访问。不要在接收回调中递归 `feed`、`poll` 或重新初始化同一实例。需要继续发送时，优先向主任务投递事件。同步回环示例仅用于演示，不应在中断上下文里处理业务回调。

## 字段和命令速查

`SYNCLINK_FIELD` 传实际变量，尤其注意 `char name[24]` 和 `char *name` 的区别。库能校验容量、标量宽度和 ID 重复，无法从裸地址识别同宽但错误的 C 类型。ID 范围为 0–255，表无需排序，两端同序或 ID 连续可以加快查找。

| 字段类型 | 本地存储 | 命令构造器 | 校验回调读取 |
| --- | --- | --- | --- |
| `SYNCLINK_U8` 到 `SYNCLINK_U64` | `uint8_t` 到 `uint64_t` | `synclink_u8` 到 `synclink_u64` | `cmd->value.u8` 等 |
| `SYNCLINK_I8` 到 `SYNCLINK_I64` | 对应有符号定宽整数 | `synclink_i8` 到 `synclink_i64` | `cmd->value.i8` 等 |
| `SYNCLINK_F32` / `SYNCLINK_F64` | IEEE 754 的 `float` / `double` | `synclink_f32` / `synclink_f64` | `cmd->value.f32` / `f64` |
| `SYNCLINK_BOOL` | `uint8_t`，只能为 0 或 1 | `synclink_bool` | `cmd->value.boolean` |
| `SYNCLINK_STRING` | NUL 结尾的 `char[N]`，最多存 N−1 字节 | `synclink_string(id, "name")` | `cmd->value.bytes.data` 及 `.len`，不能当 C 字符串使用 |
| `SYNCLINK_BYTES` | 固定长度 `uint8_t[N]`，允许任意字节 | `synclink_bytes(id, buf, sizeof(buf))` | `cmd->value.bytes.data` 及 `.len` |

标量构造器都接收 `(id, value)`。字符串和字节数组由构造器借用，直到 `synclink_send_command` 返回。重传使用原始编码帧，原变量之后可以修改。自定义结构可按约定编码进 BYTES，避免直接发送本机结构体的填充字节和指针。

## 定位常见问题

| 现象 | 优先检查 |
| --- | --- |
| 初始化失败 | 打印 `synclink_strerror(rc)`。确认 ID 唯一、宽度匹配、字符串数组有 NUL 空间，发布和命令接收端提供了 `write`。 |
| 能收到字节但镜像不更新 | 双端都使用 v2，ID 和类型一致，权限为发布和订阅。检查 `feed` 的首个错误，以及接收队列是否溢出。 |
| `SYNCLINK_ERR_OVERFLOW` | 对照[正文预算](performance.md)增大容量，或用 `synclink_send_fields` 分批。跨帧没有事务保证。 |
| `SYNCLINK_ERR_TX` | 检查队列余量、DMA 缓冲区所有权和驱动返回值。首发失败不会进入重传，重传短写仍消耗一次重试。 |
| `SYNCLINK_ERR_FULL` | 检查 `synclink_pending_count`、ACK 和轮询。即使有空槽，最老的在途请求也不能被挤出窗口。 |
| `SYNCLINK_ERR_TIMEOUT` / `SYNCLINK_ERR_STALE` | 先回读设备状态，再检查时钟、双向通路、重启和请求号复用。 |
| `SYNCLINK_ERR_BUSY` | 避免从回调递归驱动同一实例，改为排队交给主循环。 |
