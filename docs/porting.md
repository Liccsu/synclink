# 接入与排错

[首页](../README.md) · [多链路](multi-link.md) · [线上协议](protocol.md) · [内存预算](performance.md) · [平台示例](../examples/README.md)

## 构建和依赖

需要 C99、8 位字节、`stdint.h` 的定宽整数和常用 `string.h` 函数。核心不创建线程，不分配堆内存，也不直接调用任何硬件或系统 API。

- **已有源码工程**可将 `src/` 设为头文件目录，编译其中所有 `.c`。只用编解码器时只需 `synclink_codec.c` 和 `synclink_crc.c`。一般链路还需 `synclink.c`、`synclink_init.c`、`synclink_command.c`、`synclink_value.c`。本地赋值加 `synclink_assign.c`，单链路合并再加 `synclink_batch.c`。多链路管理包含前述全部模块并增加 `synclink_manager.c`。错误和检查项文本来自 `synclink_status.c`。
- **手动裁剪**时，在库和所有调用方统一定义 `SYNCLINK_ENABLE_MANAGER=0` 可缩小句柄，`SYNCLINK_ENABLE_DIAGNOSTICS=0` 去掉详细报告。两者分别对应 CMake 的 `SYNCLINK_BUILD_MANAGER=OFF` 与 `SYNCLINK_BUILD_DIAGNOSTICS=OFF`。不可混用不同配置构建的头文件和库。公开结构中的帧类型、字段类型和检查项均用定宽整数，避免枚举宽度不同导致偏移错误。跨编译器链接仍需匹配目标 ABI、对齐和调用约定。
- **CMake 子项目**使用 `add_subdirectory(synclink)` 和 `target_link_libraries(my_app PRIVATE synclink::synclink)`。作为子项目或交叉编译时默认不构建示例、测试和安装规则。设置全局裁剪选项时，在引入子目录前完成设置。
- **C++ 调用方**将库文件按 C 编译，直接包含头文件即可。C++11 可用 `synclink_config_t cfg{};` 后逐项赋值。`SYNCLINK_FIELDS` 和 `SYNCLINK_ACCESS` 使用 C99 指定初始化器，低于 C++20 时请分别设置指针和元素个数。参见[独立 C++ 调用方](../tests/consumer/main.cpp)。

安装静态库和公共头文件，供其它工程使用。

```sh
cmake -S . -B build-lib -DCMAKE_BUILD_TYPE=Release -DSYNCLINK_INSTALL=ON \
  -DSYNCLINK_BUILD_TESTS=OFF -DSYNCLINK_BUILD_EXAMPLES=OFF
cmake --build build-lib --config Release
cmake --install build-lib --config Release --prefix "$PWD/build-lib/stage"
```

在调用方配置时传 `-DCMAKE_PREFIX_PATH=/绝对路径/build-lib/stage`，并使用以下两行。

```cmake
find_package(synclink 4 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE synclink::synclink)
```

## 生命周期

1. 每条独立字节流用 `SYNCLINK_DEFINE(name)` 或[容量声明宏](performance.md)分配实例及其缓冲。宏定义的是静态对象。声明一次，后续传 `&name`。函数里的声明在多次调用之间仍是同一个实例。不要直接定义未绑定缓冲的 `synclink_t`，也不要复制、清零或移动已绑定的实例。
2. 用 [`SL_BIND`、C11 简写](fields.md) 或 `SYNCLINK_FIELD` 绑定本地变量的地址、宽度、ID、类型和允许的操作。变量及数组必须可写，表本身可放在只读存储中。初始化会复制配置，借用字段表、权限表和 `user` 指向的对象。这些对象须保持有效，运行期间不要改表。
3. 检查初始化的返回值。只有成功才开始收发。失败的重新初始化不会替换原配置。成功的重新初始化会清空半帧、在途请求和去重历史，不会重写业务变量或为被清空的请求补发回调。
4. 已加入管理器时，先调用 `synclink_manager_deinit` 解除绑定，再重新初始化。更换字段表时重新创建独立批次。
5. 若仅丢失了输入字节，调用 `synclink_reset_rx` 丢弃半帧。正常分片之间无需重置。重启或重新建立会话前，先阅读[会话边界](protocol.md)。

## 配置预检

通常直接调用 `synclink_open`、`synclink_listen` 或 `synclink_init` 即可。三者都执行配置校验。需要排错或在启动之前估算容量时，使用 `synclink_check`。它不会读写业务变量、调用用户回调或改变当前会话。报告由调用方临时提供，可传 NULL。

下面是一个带日志的调试入口。把 `SYNCLINK_DEFINE_PUBLISHER(sender, 5)` 绑定到 ID 0 的 U32 发布字段时，会得到 `TX payload, field 0, required 6, available 5`。如果容量足够但缺少发送回调，检查项变为 `write`。

```c
#include "synclink.h"
#include <inttypes.h>
#include <stdio.h>

int open_checked(synclink_t *link, const synclink_config_t *cfg)
{
    synclink_report_t r;
    int rc = synclink_check(link, cfg, &r);
    if (rc) {
        printf("%s", synclink_check_name(r.item));
        if (r.field_id != SYNCLINK_NO_FIELD) printf(", field %u", (unsigned)r.field_id);
        if (r.required || r.available) {
            printf(", required %" PRIu32 ", available %" PRIu32, r.required, r.available);
        }
        printf(" (%s)\n", synclink_strerror(rc));
        return rc;
    }
    if (r.tx_all > r.tx_capacity) puts("send_all may exceed TX capacity");
    if (r.rx_single > r.rx_capacity) puts("check the maximum incoming string length");
    if (r.direct_write_id != SYNCLINK_NO_FIELD) puts("DATA can bypass command validation");
    return synclink_init(link, cfg);
}
```

- 失败时查看首个 `item`、`field_id` 和 `type`。ID 0 是合法字段，`SYNCLINK_NO_FIELD` 表示与具体字段无关。`required` 与 `available` 可能表示字节数、权限位、配置值与上限，或回调的有无。纯逻辑错误时二者可能都为 0。
- 成功时再读容量统计。`tx_single`、`rx_single` 取各自方向单字段的最大正文，接收还会计入配置需要的命令头及 ACK。`tx_all` 是所有可发布字段的最大正文之和。字段能单独发出而总和过大时仍可初始化。可用 `synclink_flush` 分帧，或自行选择同帧字段。
- 一个固定长度字段连单帧都装不下时，初始化直接报错。字符串按空串校验最小正文，报告按最大有效长度估计。接收方还应按**对端实际发出的最大多字段帧**配置 RX。预检只掌握本地信息。
- 计划发起命令时可设置 `.send_commands = true`，提前检查发送槽、`write` 和 `now_ms`。设置结果回调、请求号、超时、次数或对端窗口也会触发该检查。这个选项用于预检，调用发送命令接口时仍按真实资源与回调判断。
- 预检只校验配置，运行中重新初始化还会检查是否忙或已加入管理器。关闭 `SYNCLINK_BUILD_DIAGNOSTICS` 可去掉报告 API，初始化仍会拒绝错误配置。库本身不依赖日志或标准输出。

## 接入传输层

**发送**时，`write(user, data, len)` 收到完整二进制帧。函数返回前必须同步写完或复制到发送队列。库会复用这段内存，异步操作不能保留 `data`。队列满时建议整帧拒绝并返回 0。任何非 `len` 的返回值都算短写。不要把驱动的负错误码直接转换成无符号长度。

**接收**时，以实际收到的字节数调用 `synclink_feed`。输入可以是部分帧、完整帧或连续多帧。遇到环形队列的末尾可分两次喂入。不要用 `strlen` 处理线上数据。解析器会消费整批输入并返回第一个错误，后续有效帧仍会被处理。启用管理层在线检测时也使用同一个入口，有效帧自动刷新计时。

**计时**只在发起命令、监测超时或周期心跳时需要。`now_ms(user)` 返回单调递增的 `uint32_t` 毫秒计数，允许自然回绕。默认 ACK 超时 200 ms 时，建议每 10–20 ms 处理一次轮询。先处理已到达的 ACK，再调用 `synclink_poll` 或管理层的 `synclink_process`。超时应覆盖排队、传输和对端处理时间。避免计时停顿或跨越完整的计数周期。

## 回调和并发

所有回调同步执行，沿用各自链路的 `user`。每个实例和共用的管理器应由一个执行上下文串行驱动。中断或异步完成通知只需将输入交给接收队列。跨任务共享业务变量时需由应用同步。

| 回调 | 时机和约束 |
| --- | --- |
| `accept_command(user, cmd)` | 通过权限、类型、长度检查后，写入前调用。返回 `true` 才写入。省略时默认接受合法值。只做业务校验。 |
| `on_update(user, id)` | 接收整帧 DATA 且所有订阅值已写入后，按本端表顺序通知。CMD 成功写入后也会通知。即使值相同也会通知。 |
| `on_result(user, request, id, status)` | 收到有效 ACK 或最终超时时，从在途表移除请求后通知一次。直接内存回环时可能早于发送函数返回，请优先使用回调里的请求号。 |
| `on_state(user, online)` | 仅在管理层开启在线检测并发生状态变化时调用。 |

命令的字节指针等临时数据仅在对应调用期间有效。回调中不要递归驱动同一实例或重新初始化它。同步回环可以在 `write` 中向对端投递并接收即时 ACK。要继续发送，优先标记待发布字段或将操作交给下一轮主循环。

## 字段和命令速查

`SYNCLINK_FIELD` 传实际变量，尤其注意 `char name[24]` 和 `char *name` 的区别。库能校验容量、标量宽度和 ID 重复，无法从裸地址识别同宽但错误的 C 类型。ID 范围为 0–255，表无需排序，两端同序或 ID 连续可以加快查找。

| 字段类型 | 本地存储 | 命令构造器 | 校验回调读取 |
| --- | --- | --- | --- |
| `SYNCLINK_U8` 到 `SYNCLINK_U64` | `uint8_t` 到 `uint64_t` | `synclink_u8` 到 `synclink_u64` | `cmd->value.u8` 等 |
| `SYNCLINK_I8` 到 `SYNCLINK_I64` | 对应有符号定宽整数 | `synclink_i8` 到 `synclink_i64` | `cmd->value.i8` 等 |
| `SYNCLINK_F32` / `SYNCLINK_F64` | IEEE 754 的 `float` / `double` | `synclink_f32` / `synclink_f64` | `cmd->value.f32` / `f64` |
| `SYNCLINK_BOOL` | 单字节 `bool`，显式注册也可用仅含 0 或 1 的 `uint8_t` | `synclink_bool` | `cmd->value.boolean` |
| `SYNCLINK_STRING` | NUL 结尾的 `char[N]`，最多存 N−1 字节 | `synclink_string(id, "name")` | `cmd->value.bytes.data` 及 `.len`，不能当 C 字符串使用 |
| `SYNCLINK_BYTES` | 固定长度 `uint8_t[N]`，允许任意字节 | `synclink_bytes(id, buf, sizeof(buf))` | `cmd->value.bytes.data` 及 `.len` |

标量构造器都接收 `(id, value)`。字符串和字节数组由构造器借用，直到 `synclink_send_command` 返回。重传使用原始编码帧，原变量之后可以修改。自定义结构可按约定编码进 BYTES，避免直接发送本机结构体的填充字节和指针。

## 定位常见问题

| 现象 | 优先检查 |
| --- | --- |
| 初始化失败 | 用 [`synclink_check`](#配置预检) 定位到字段和检查项。确认使用声明宏、字段 ID 唯一、宽度匹配、权限没有越界，发布或接收命令时已提供 `write`。 |
| 收到字节但变量未更新 | 核对输入来源、协议版本、ID、类型、订阅权限和每批 `feed` 的返回值。共用表时也要检查该链路的权限表。 |
| `SYNCLINK_ERR_OVERFLOW` | 按[正文预算](performance.md)检查双端容量。单字段必须能独立装入一帧。 |
| `SYNCLINK_ERR_TX` | 检查队列余量、缓冲区所有权和驱动返回值。命令首发失败不登记重传，重传短写仍消耗一次尝试。 |
| `SYNCLINK_ERR_FULL` | 查看 `synclink_pending_count`、ACK 和轮询。即使有空槽，最老的在途请求也不能被挤出对端去重窗口。 |
| `SYNCLINK_ERR_DISABLED` | 检查本实例收发容量、在途数、去重窗口，以及构建时是否裁掉命令功能。 |
| `SYNCLINK_ERR_TIMEOUT` 或 `SYNCLINK_ERR_STALE` | 先回读实际值，再检查时钟、双向通路、窗口、请求号复用和重启。 |
| `SYNCLINK_ERR_BUSY` | 检查是否递归操作同一实例，或在解除管理之前重新初始化。 |
| `SYNCLINK_ERR_CONFLICT` | 用同一次 `synclink_set` 写入的各路发布字段需绑定相同地址、类型及容量。不同变量可分组或按链路赋值。 |
| `online` 一直为假 | 检查 `offline_ms`、`now_ms` 和 `synclink_feed`，确认对端定期向本端发送有效帧。 |
