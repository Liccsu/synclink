# 容量、内存和性能

[首页](../README.md) · [多链路指南](multi-link.md) · [协议格式](protocol.md) · [接入与排错](porting.md)

## 从默认值开始

每行声明都生成一个静态句柄和这条链路自己的存储。使用整数常量指定容量，编译器会拒绝超出范围的声明。不同容量共用一份库代码。只改超时或重传次数时，保留原声明，修改初始化配置即可。

| 声明 | 适用场景 |
| --- | --- |
| `SYNCLINK_DEFINE(name)` | 默认双向通信。DATA 发送正文 128 字节，接收正文 128 字节，单值 32 字节，2 条在途命令，接收窗口 8。 |
| `SYNCLINK_DEFINE_SIZED(name, tx, rx)` | 只改收发容量，其余沿用默认值。 |
| `SYNCLINK_DEFINE_DATA(name, tx, rx)` | 只收发 DATA。没有在途表、命令缓存和去重表。单值上限为协议允许的 255 字节，还要能装入对应帧。 |
| `SYNCLINK_DEFINE_CUSTOM(name, tx, rx, value, count, win)` | 分别调整正文、单值、在途命令和去重窗口。 |

`tx` 是 DATA 正文上限，`rx` 是接收任意帧的正文上限。两者范围 0–65273，单位为字节。`tx = 0` 不预留字段发送区，命令、ACK 和空心跳使用独立的发送路径。`rx = 0` 禁用接收，必须同时关闭命令发送和接收。

- `value` 为 8–255，限制开放的字符串、字节数组及发送命令的值长度。字符串不计尾部 NUL。标量按固定宽度编码。
- `count` 为 0–255。0 关闭发起命令。非零时 `rx` 至少为 5，以容纳 ACK。
- `win` 为 0–255。0 关闭命令接收。只接收命令时可令 `count = 0` 并保留 `win`。只发送命令则相反。

## 估算帧长

一项字段需要 `2 + 值长度` 字节，长度达到 15 时再加一个长度字节。一个 U32、一个 F32、一个 BOOL 和最长 23 字节的字符串共需 `6 + 6 + 3 + 26 = 41` 个正文字节。选择 64 字节可以留出扩展空间。

DATA 正文为字段长度之和，CMD 正文为 4 字节请求号加一个字段，ACK 正文固定 5 字节。两端分别核算对方能发出的最大正文。驱动发送队列还要考虑封帧开销，正文 n 字节时完整线上帧最多为 `SYNCLINK_FRAME_SIZE(n)` 字节。

单链路 `synclink_send_all` 和 `synclink_send_fields` 要求所选字段能放入一帧。管理层自动分帧只适用于 `synclink_publish_all` 和合并的待发变更。任何单个字段都不能跨帧。

## 独立设置重传

| `synclink_config_t` 成员 | 省略或为 0 时 | 非零范围和用法 |
| --- | --- | --- |
| `ack_timeout_ms` | 200 ms | 1–2147483647，首发及每次重传后等待 ACK 的时长 |
| `max_attempts` | 4 次 | 1–256，包含首发。1 只发一次并等待 ACK |
| `peer_window` | 优先用本实例的非零 `win`，否则用构建默认窗口 | 1–255，对端实际的接收去重窗口。须不小于 `count`，且不应大于对端窗口 |
| `first_request` | 1 | 1–4294967295，当前会话的第一个请求号 |

若对端窗口为 4，本端只需单条命令在途，`SYNCLINK_DEFINE_CUSTOM(client, 0, 5, 8, 1, 0)` 配合 `.peer_window = 4` 足以发起标量命令并接收 ACK。重传使用缓存的原始帧，变量在首发后可修改。若希望每次等待 50 ms，最多重发一次，可设置 `.ack_timeout_ms = 50, .max_attempts = 2`。

## 计算静态 RAM

`synclink_ram_size(&link)` 可以在初始化前调用。它统计句柄和该配置实际需要的各个数组。`sizeof(synclink_t)` 仅包含句柄，无法代表完整实例。以下各项按启用情况相加。

| 项目 | 字节 |
| --- | --- |
| 句柄 | `sizeof(synclink_t)` |
| DATA 发送，`tx > 0` | `SYNCLINK_FRAME_SIZE(tx)` |
| 接收，`rx > 0` | `SYNCLINK_FRAME_SIZE(rx) - 2` |
| 命令发送 | `count × (sizeof(synclink_pending_t) + SYNCLINK_SLOT_SIZE(value))` |
| 命令接收 | `win × sizeof(synclink_record_t)` |
| 可选管理层 | 每组 `sizeof(synclink_manager_t)`，每条成员链路 `sizeof(synclink_peer_t)` |

下表是 32 位 Arm 和 Xtensa 两种目标用 GCC 14.2、`-std=c99 -Os -ffunction-sections -fdata-sections` 得到的对象符号大小之和。两者的句柄均为 72 字节。不要将主机的指针宽度代入目标的内存预算。

| 配置 | 每条链路静态 RAM |
| --- | ---: |
| 只发布单个 U32，`DATA(name, 6, 0)` | 84 B |
| 只发起标量命令并接收 ACK，`CUSTOM(name, 0, 5, 8, 1, 0)` | 114 B |
| 接收数据和命令，`CUSTOM(name, 0, 64, 24, 0, 4)` | 156 B |
| 双向数据，`DATA(name, 64, 64)` | 210 B |
| 小容量双向，`CUSTOM(name, 64, 64, 24, 1, 4)` | 275 B |
| v3 默认，`CUSTOM(name, 128, 128, 32, 2, 8)` | 484 B |
| v3 按旧默认容量，`CUSTOM(name, 512, 512, 64, 4, 16)` | 1530 B |
| v2 默认，提交 `eea7eee` | 1004 B |

表中 `DATA`、`CUSTOM` 省略了宏前缀 `SYNCLINK_DEFINE_`。管理器为 12 B，每项成员记录为 64 B，含覆盖全部 256 个 ID 的 32 B 待发位图。例如一个 84 B 的发布端与一个 275 B 的双向端共用管理器，合计 `84 + 275 + 12 + 2 × 64 = 499 B`。

需另计对齐、业务变量、传输队列和字段表。每个实例还有一份可放入只读段的 32 B 存储描述符。字段表项在上述目标上各为 12 B，可将字段表和权限表声明为 `static const`。C99 不支持零长数组，部分工具链的未优化构建可能保留未引用的占位对象。最终用链接映射文件确认静态占用。

## 栈和代码体积

v3 默认使用更小的容量。**相同容量下，发送区由栈移入静态存储，静态 RAM 会增加。** 好处是发送栈不再随最大帧长增长，某条大容量链路也不会改变其他链路的收发空间。

使用同一 32 位 Arm 指令模拟环境、Newlib Nano 和 32 个 U32 字段，分别链接 v2 和设置为相同容量的 v3。写回调只复制一次。下表记录完整调用链的最低栈指针和执行指令数，不含中断、任务切换、硬件等待或真实业务回调。指令数不是时钟周期。

| 操作 | v2 栈峰值 | v3 栈峰值 | v2 指令数 | v3 指令数 |
| --- | ---: | ---: | ---: | ---: |
| 发一个字段 | 124 B | 96 B | 333 | 415 |
| 全量发 32 个字段 | 636 B | 80 B | 7044 | 7346 |
| 收 32 个同序字段 | 172 B | 204 B | 10448 | 9489 |
| 发起一条 U32 命令 | 132 B | 136 B | 485 | 545 |
| 接收 U32 命令并回复 ACK | 180 B | 208 B | 1265 | 1019 |

32 位 Arm 的 `-Os` 编译结果中，核心四个对象的 text 合计约 4.3 KiB，错误文字约 0.5 KiB，可选管理层约 1.4 KiB。静态链接时未引用的管理层或错误文字对象可整项省去。用 `-Wl,--gc-sections` 还可移除未调用的函数。对象合计不等于最终程序镜像增量。

## 构建时裁剪

通常只需调整各实例的声明。若整个项目都不用管理层或命令功能，再裁掉相应代码。

```sh
cmake -S . -B build-data -DSYNCLINK_BUILD_MANAGER=OFF \
  -DSYNCLINK_ENABLE_CMD_TX=OFF -DSYNCLINK_ENABLE_CMD_RX=OFF \
  -DSYNCLINK_TX_PAYLOAD_SIZE=64 -DSYNCLINK_RX_PAYLOAD_SIZE=64
cmake --build build-data --parallel
ctest --test-dir build-data --output-on-failure
```

`SYNCLINK_BUILD_MANAGER` 是 CMake 选项。命令收发开关会影响整个库，关闭后不能在单个实例中重新开启。仅令 `SYNCLINK_MAX_PENDING=0` 会改变默认实例的槽数，仍允许自定义实例分配槽。

[默认值头文件](../src/synclink_config.h)中的 `TX_PAYLOAD_SIZE`、`RX_PAYLOAD_SIZE`、`MAX_VALUE_SIZE`、`MAX_PENDING`、`CMD_WINDOW`、`CMD_ACK_TIMEOUT_MS` 和 `CMD_MAX_RETRIES` 均带 `SYNCLINK_` 前缀。全局默认的收发容量范围为 1–65273。`CMD_MAX_RETRIES` 只计重传，默认 3，对应 `max_attempts = 4`。统一使用 CMake 导出的目标可让库与应用获得一致的宏。手动构建时所有编译单元应使用同一份全局配置。

## 复测

主机[微基准](../benchmarks/benchmark.c)对 1、8、32 个连续 ID 的 U32 字段分别测量发送、整帧接收和逐字节接收。两端通过内存复制连接。计时不包含实际物理链路的等待时间。

```sh
cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release -DSYNCLINK_BUILD_BENCHMARKS=ON
cmake --build build-bench --target synclink_bench synclink_multi_bench --config Release
./build-bench/synclink_bench
./build-bench/synclink_multi_bench
```

在同一 x86-64 主机上使用 GCC 14.2 和 Release 构建，固定到同一逻辑 CPU，交替运行 11 轮。下表为每帧 CPU 时间中位数，单位为 ns。左值对应提交 `eea7eee`，右值对应 v3。主机负载会影响结果，不能直接换算为目标平台吞吐量。

| 字段数 | 帧长 | 全量发送 | 整帧接收 | 逐字节接收一帧 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 12 B | 26.7 → 35.7 | 44.7 → 51.8 | 97.5 → 91.5 |
| 8 | 54 B | 181.9 → 185.9 | 275.1 → 290.6 | 566.2 → 423.4 |
| 32 | 198 B | 801.8 → 815.6 | 1301.2 → 1076.5 | 2127.6 → 1720.3 |

这组测试中，逐字节接收与 32 字段整帧接收更快。短帧发送和部分整帧接收有额外开销。能取得一整段输入时，仍建议每次提交整段字节。

[多链路基准](../benchmarks/multi_link.c)让 8 个 U32 字段在一轮内各改变两次。第一路只订阅两个值，每帧容纳一个，另两路订阅全部值，每帧分别容纳 4 个和 8 个。测试执行 50,000 轮，同时断言完整帧数和字节数。

| 策略 | 每轮帧数 | 每轮线上字节数 |
| --- | ---: | ---: |
| 每次赋值后立即发布 | 36 | 432 |
| 赋值后标记，轮末合并发布 | 5 | 138 |

在这个场景中，合并发送节约约 68% 的传输字节，只保留一轮内的最终值。需要保留中间变化时应立即发送或使用应用层事件队列。

默认 CTest 套件覆盖协议向量、分片和重同步、权限、时钟和请求号回绕、去重窗口参考模型、重传、最大容量及多链路短写。自定义全局资源宏时只运行适配该组合的测试。仅关闭管理层时仍运行完整核心套件。

[CI](../.github/workflows/ci.yml)还包括严格 C99、ASan、UBSan、QEMU 大端测试和安装包调用。可用带 libFuzzer 的 Clang 进一步检查[随机输入分片](../tests/fuzz_feed.c)与[多链路随机投递](../tests/fuzz_manager.c)。

```sh
mkdir -p build
for target in fuzz_feed fuzz_manager; do
  clang -std=c99 -O1 -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
    -Isrc src/*.c "tests/$target.c" -o "build/$target"
  "build/$target" -runs=50000 -max_len=2048
done
```
