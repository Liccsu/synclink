# 资源预算与性能复测

[返回首页](../README.md) · [移植与排错](porting.md)

## 先确定容量

所有缓冲区都是定长的。CMake 用户可通过 `-DSYNCLINK_...=值` 配置，库会把同一组宏传递给链接它的目标。手动构建时在所有编译单元统一定义，或修改 [synclink_config.h](../src/synclink_config.h)。更改容量后重新编译库和应用。不同配置下的 `synclink_t` 布局可能不同。

| 宏，省略 `SYNCLINK_` | 默认 | 范围及用途 |
| --- | ---: | --- |
| `TX_PAYLOAD_SIZE` | 512 | 1–65273，单帧 DATA 正文上限 |
| `RX_PAYLOAD_SIZE` | 512 | 1–65273，所有接收帧正文的上限，发起命令时至少为 5 |
| `MAX_VALUE_SIZE` | 64 | 8–255，单个字符串或字节数组的最大有效字节数，不计 NUL |
| `MAX_PENDING` | 4 | 0–CMD_WINDOW，同时在途命令数。0 裁掉发送端和重传缓冲 |
| `ENABLE_CMD_RX` | 1 | 0 或 1，设为 0 裁掉命令接收端和去重记录 |
| `CMD_WINDOW` | 16 | 1–255，请求号窗口，两端保持一致 |
| `CMD_ACK_TIMEOUT_MS` | 200 | 1–2147483647，ACK 超时毫秒数 |
| `CMD_MAX_RETRIES` | 3 | 0–255，首发以外的重试次数 |

一个字段占 `2 + 值长度` 字节，长度 ≥ 15 时再加 1 字节。批量 DATA 需要容纳所有选定字段。CMD 正文为 4 字节请求号加一个字段，ACK 正文固定 5 字节，二者使用专用的发送缓冲。接收容量至少覆盖对端可能发送的最大正文。完整线上帧大小上限由 `SYNCLINK_FRAME_SIZE(n)` 给出。

例如发布一个 U32、一个 F32、一个 BOOL 和最长 23 字节的设备名，最坏 DATA 正文为 `6 + 6 + 3 + 26 = 41` 字节。再增加一个 U32 目标值后为 47 字节。双端演示可以将 TX、RX 均调为 64，将 MAX_VALUE_SIZE 调为 24。

## Cortex-M4 存储开销

使用 arm-none-eabi-gcc 14.2.1，`-std=c99 -mcpu=cortex-m4 -mthumb -Os -ffunction-sections -fdata-sections -fstack-usage`。单位均为字节。以仓库初始提交 `f52156d` 为基准。

| 配置 | 实例 RAM | 单字段发送函数栈帧 | 批量发送主函数栈帧 | 全部库对象 text 合计 |
| --- | ---: | ---: | ---: | ---: |
| 初始版本，8 在途 | 1652 | 528 | 544 | 1763 |
| v2，8 在途 | 1372 | 96 | 608 | 3847 |
| v2 默认，4 在途 | 1004 | 96 | 608 | 3833 |
| v2，MAX_PENDING=0 | 628 | 96 | 608 | 3151 |
| 小容量双向，1 在途 | 188 | 56 | 160 | 3731 |
| 小容量纯 DATA | 108 | 56 | 160 | 2689 |

- 小容量组合均为 TX=64、RX=64、MAX_VALUE_SIZE=24。双向组合的 CMD_WINDOW=4。纯 DATA 关闭命令收发。
- 实例 RAM 仅统计 `sizeof(synclink_t)`。v2 通过引用使用字段表，表项在该目标上每个 12 字节，建议放在 `static const` 只读段。还需另计用户变量和驱动队列。初始版本的字段表内置于实例。
- 表中栈数据是编译器 `.su` 输出的**单个函数**开销。初始版本两条发送路径还会嵌套调用占 544 字节的 `emit_frame`。v2 在同一缓冲就地封帧，批量入口为 `send_batch`，编码函数栈帧为 28 字节。实际任务栈还要计入调用链、用户回调、C 库及中断。不要把协议允许的最大帧长直接当作小 MCU 的栈预算。
- v2 用更多指令和只读数据换取校验、去重、权限、错误描述与可恢复的帧边界。text 来自 `arm-none-eabi-size -t`，包含可选的错误字符串对象（505 字节），不等于最终固件 Flash 增量。未调用 `synclink_strerror` 时静态链接器可以省掉该对象。可结合 `-Wl,--gc-sections` 和链接映射文件检查实际保留的代码。

### 发送调用链的栈高水位

另外用 Unicorn 2.1.4 模拟 Cortex-M4 指令，链接 Newlib Nano。以默认参数、32 个 U32 字段、一次 `memcpy` 的内存串口回调运行，逐条记录函数入口到返回期间的最低栈指针。结果含嵌套调用，未计中断、任务切换和真实驱动。

| 操作 | 初始版本 | v2 |
| --- | ---: | ---: |
| 发送第一个字段 | 1108 B | 124 B |
| 全量发送 | 1124 B | 636 B |
| 发起一条 U32 命令 | 172 B | 132 B |
| 接收 U32 命令并回复 ACK | 676 B | 180 B |
| 接收全量 DATA | 120 B | 172 B |

v2 的批量接收额外记录已见 ID，以检查重复字段并在整帧写回后通知。真实项目请用实际任务、驱动和回调重新测量。

## 主机微基准

在同一台 x86-64 主机（Xeon Platinum 8573C、GCC 14.2、`-O3 -DNDEBUG`）上固定到同一逻辑 CPU，两个版本交替运行 7 轮，取每帧 CPU 时间中位数。字段均为连续 ID 的 U32，数据为 `i * 12345 + 5000`，写回调复制一次，接收端不装通知回调。旧版使用对应的逐项登记 API。数据仅说明此工作负载下的软件开销，不含 UART 等待时间，也不能推出真实 MCU 的吞吐量。

| 字段数 | 帧长，字节 | 全量发送，ns | 整帧接收，ns | 逐字节接收一帧，ns |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 15 → 12 | 63.3 → 24.0 | 96.8 → 36.2 | 112.7 → 85.1 |
| 8 | 64 → 54 | 455.7 → 193.3 | 611.4 → 277.0 | 717.7 → 491.6 |
| 32 | 232 → 198 | 1731.4 → 795.2 | 2690.7 → 1131.4 | 2948.7 → 1854.8 |

运行 [v2 基准](../benchmarks/benchmark.c) 时使用 Release 构建。实际设备上推荐一次喂入 UART 已收的整段数据，多个高频字段可合并成一帧。

```sh
cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release -DSYNCLINK_BUILD_BENCHMARKS=ON
cmake --build build-bench --target synclink_bench --config Release
./build-bench/synclink_bench
```

## 回归检查

默认 CTest 套件包含独立字节向量、分片与重同步、畸形 TLV、权限、时钟与请求号回绕、重传、重复 ACK、乱序和容量上下限。可使用带 libFuzzer 的 Clang 运行额外的[随机分片检查](../tests/fuzz_feed.c)。

```sh
mkdir -p build/corpus
clang -std=c99 -O1 -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
  -Isrc src/*.c tests/fuzz_feed.c -o build/fuzz_feed
./build/fuzz_feed -runs=100000 -max_len=2048 build/corpus
```

[CI 配置](../.github/workflows/ci.yml)还包含主机多平台构建、Cortex-M4 编译和 QEMU s390x 大端测试。上板前另测串口噪声、DMA 队列满、两端独立复位和真实任务栈高水位。
