# 容量、内存和性能

[首页](../README.md) · [多链路指南](multi-link.md) · [协议格式](protocol.md) · [接入与排错](porting.md)

## 从默认值开始

每行声明都生成一个静态句柄和这条链路自己的存储。使用整数常量指定容量，编译器会拒绝超出范围的声明。不同容量共用一份库代码。只改超时或重传次数时，保留原声明，修改初始化配置即可。

| 声明 | 适用场景 |
| --- | --- |
| `SYNCLINK_DEFINE(name)` | 默认双向通信。DATA 发送正文 128 字节，接收正文 128 字节，单值 32 字节，2 条在途命令，接收窗口 8。 |
| `SYNCLINK_DEFINE_SMALL(name)` | 紧凑双向。收发正文各 64 字节，单值 16 字节，1 条在途命令，接收窗口 4。命令收发分别由 `SYNCLINK_ENABLE_CMD_TX` 和 `SYNCLINK_ENABLE_CMD_RX` 控制，设置 `SYNCLINK_MAX_PENDING=0` 仍保留已启用的发送槽。 |
| `SYNCLINK_DEFINE_PUBLISHER(name, tx)` | 只发布 DATA，不预留接收区。 |
| `SYNCLINK_DEFINE_SUBSCRIBER(name, rx)` | 只订阅 DATA，不预留发送区，使用 `synclink_listen` 即可初始化。 |
| `SYNCLINK_DEFINE_SIZED(name, tx, rx)` | 只改收发容量，其余沿用默认值。 |
| `SYNCLINK_DEFINE_DATA(name, tx, rx)` | 只收发 DATA。没有在途表、命令缓存和去重表。单值上限为协议允许的 255 字节，还要能装入对应帧。 |
| `SYNCLINK_DEFINE_CUSTOM(name, tx, rx, value, count, win)` | 分别调整正文、单值、在途命令和去重窗口。 |
| `SYNCLINK_DEFINE_PROFILE(name, FAST)` | 复用项目常量 `FAST_TX`、`FAST_RX`、`FAST_VALUE`、`FAST_PENDING` 和 `FAST_WINDOW`，前缀由项目选择。 |

`tx` 是 DATA 正文上限，`rx` 是接收任意帧的正文上限。两者范围 0–65273，单位为字节。`tx = 0` 不预留字段发送区，命令、ACK 和空心跳使用独立的发送路径。`rx = 0` 禁用接收，必须同时关闭命令发送和接收。

- `value` 为 8–255，限制开放的字符串、字节数组及发送命令的值长度。字符串不计尾部 NUL。标量按固定宽度编码。
- `count` 为 0–255。0 关闭发起命令。非零时 `rx` 至少为 5，以容纳 ACK。
- `win` 为 0–255。0 关闭命令接收。只接收命令时可令 `count = 0` 并保留 `win`。只发送命令则相反。

## 估算帧长

一项字段需要 `2 + 值长度` 字节，长度达到 15 时再加一个长度字节。一个 U32、一个 F32、一个 BOOL 和最长 23 字节的字符串共需 `6 + 6 + 3 + 26 = 41` 个正文字节。选择 64 字节可以留出扩展空间。

DATA 正文为字段长度之和，CMD 正文为 4 字节请求号加一个字段，ACK 正文固定 5 字节。两端分别核算对方能发出的最大正文。驱动发送队列还要考虑封帧开销，正文 n 字节时完整线上帧最多为 `SYNCLINK_FRAME_SIZE(n)` 字节。

单链路 `synclink_send_all` 和 `synclink_send_fields` 要求所选字段能放入一帧。单链路的 `synclink_flush`、管理层的 `synclink_publish_all` 和 `synclink_process` 会按容量自动分帧。任何单个字段都不能跨帧。

## 独立设置重传

| `synclink_config_t` 成员 | 省略或为 0 时 | 非零范围和用法 |
| --- | --- | --- |
| `ack_timeout_ms` | 200 ms | 1–2147483647，首发及每次重传后等待 ACK 的时长 |
| `max_attempts` | 4 次 | 1–256，包含首发。1 只发一次并等待 ACK |
| `peer_window` | 优先用本实例的非零 `win`，否则用构建默认窗口 | 1–255，对端实际的接收去重窗口。须不小于 `count`，且不应大于对端窗口 |
| `first_request` | 1 | 1–4294967295，当前会话的第一个请求号 |

若对端窗口为 4，本端只需单条命令在途，`SYNCLINK_DEFINE_CUSTOM(client, 0, 5, 8, 1, 0)` 配合 `.peer_window = 4` 足以发起标量命令并接收 ACK。重传使用缓存的原始帧，变量在首发后可修改。若希望每次等待 50 ms，最多重发一次，可设置 `.ack_timeout_ms = 50, .max_attempts = 2`。

## 计算静态 RAM

`synclink_ram_size(&link)` 初始化前即可调用。结果包含句柄和各项已启用的存储。`sizeof(synclink_t)` 只计句柄。需要单独预算的组件列在表格末尾。

| 项目 | 字节数 |
| --- | --- |
| 句柄 | `sizeof(synclink_t)` |
| DATA 发送，`tx > 0` | `SYNCLINK_FRAME_SIZE(tx)` |
| 接收，`rx > 0` | `SYNCLINK_FRAME_SIZE(rx) - 2` |
| 发起命令，`count > 0` | `sizeof(synclink_outbox_t) + count × (sizeof(synclink_pending_t) + SYNCLINK_SLOT_SIZE(value))` |
| 接收命令，`win > 0` | `sizeof(synclink_inbox_t) + win × sizeof(synclink_record_t)` |
| 单独预算的单链路批次 | 每个 `sizeof(synclink_batch_t)` |
| 单独预算的管理层 | 每组 `sizeof(synclink_manager_t)`，每路 `sizeof(synclink_peer_t)`，已含待发标记 |

下表为 32 位 Arm 和 Xtensa 两种目标在 GCC 14.2、`-std=c99 -Os -ffunction-sections -fdata-sections` 下实际保留的数据段和零初始化段符号大小之和。两者在以下配置上的结果一致。表内简写省略 `SYNCLINK_DEFINE_` 前缀。默认启用管理支持，手动或通过 CMake 关闭后，每个实例再节省 4 B。

| 配置 | v3 | v4 |
| --- | ---: | ---: |
| 单个 U32 只发布，`PUBLISHER(name, 6)` | 84 B | 56 B |
| 单个 U32 只订阅，`SUBSCRIBER(name, 6)` | 82 B | 54 B |
| 发起标量命令并接收 ACK，`CUSTOM(name, 0, 5, 8, 1, 0)` | 114 B | 102 B |
| 接收数据和命令，`CUSTOM(name, 0, 64, 24, 0, 4)` | 156 B | 140 B |
| 双向数据，`DATA(name, 64, 64)` | 210 B | 182 B |
| 紧凑双向，`SMALL(name)` 的等效配置 | 267 B | 267 B |
| 默认双向，`SYNCLINK_DEFINE(name)` | 484 B | 484 B |
| 大容量，`CUSTOM(name, 512, 512, 64, 4, 16)` | 1530 B | 1530 B |

v4 将发起命令和接收命令的状态从句柄移到实例按需分配的独立对象。32 位句柄从 72 B 减到 44 B，命令发送状态 16 B、接收状态 12 B。仅用 DATA 时两项都省去。

- 单链路合并变更额外占 **40 B**。仅使用 `synclink_send`、`synclink_send_all` 或 `synclink_send_fields` 时无需该对象。
- 管理器 12 B，每项成员记录 72 B，含覆盖全部 256 个 ID 的 32 B 变更位图。一个 56 B 的发布端和一个 267 B 的紧凑端共用管理器，合计 `56 + 267 + 12 + 2 × 72 = 479 B`。
- 另计对齐、业务变量、传输队列和字段表。每实例还有一份可放入只读段的 40 B 存储描述符。每项字段 12 B。字段表和权限表可声明为 `static const`。指针重定位、链接脚本和未优化构建保留的占位对象都可能改变最终 RAM。请核对目标链接映射文件。

## 32 位栈、指令和代码体积

用同一份[测量程序](../benchmarks/target.c)分别链接 v3（`9dbc15e`）和 v4。配置为 `CUSTOM(name, 192, 192, 64, 4, 16)`，共 32 个连续 ID 的 U32 字段，写回调检查长度后复制一次。交叉编译采用 GCC 14.2.1、`-march=armv7e-m -mthumb -Os`、Newlib Nano 和链接时垃圾回收。使用 Unicorn 2.1.4 记录从函数入口到返回的最低栈指针和指令数。指令数用于比较这条执行路径，不能直接换算为硬件耗时。

| 操作 | v3 栈峰值 | v4 栈峰值 | v3 指令 | v4 指令 |
| --- | ---: | ---: | ---: | ---: |
| 初始化 | 164 B | 204 B | 2982 | 3229 |
| 发送单个 U32 | 96 B | 64 B | 411 | 342 |
| 接收单个 U32 | 208 B | 212 B | 523 | 511 |
| 一帧发送 32 个字段 | 80 B | 84 B | 7342 | 5928 |
| 整帧接收 32 个字段 | 204 B | 200 B | 9489 | 8349 |
| 逐字节接收 32 个字段 | 220 B | 216 B | 17941 | 16125 |
| 发起一条 U32 命令 | 136 B | 144 B | 547 | 511 |
| 接收命令并回复 ACK | 208 B | 216 B | 1021 | 1002 |
| 接收 ACK | 192 B | 192 B | 446 | 457 |

这组数据中，已有变量的单字段发送指令减少约 17%，32 字段合帧发送指令减少约 19%，整帧接收减少约 12%。初始化、ACK 和部分调用的栈开销有所增加。短帧原地封装的收益与发送区容量相关。业务回调、实际输入和编译器版本都会影响结果。

整帧测量程序链接后的 `.text` 含应用和只读数据，v3 为 5292 B，v4 为 6180 B。关闭管理支持和详细报告后，v4 为 5732 B，初始化峰值栈为 156 B。测量程序使用命令收发，未引用独立批次、管理器、错误文本或 Studio。真实工程的增量应以最终镜像为准。

如果改用 `synclink_send` 对单个 U32 赋值并发送，同一环境记录到 374 条指令、128 B 峰值栈。该测试程序的 `.text` 为 6884 B，包含本地类型检查与赋值路径。已经更新过变量时可直接调用 `synclink_send_field`。

可选的[复测脚本](../benchmarks/arm.py)依赖 Arm 裸机 GCC、Newlib Nano 和 Python 的 `unicorn`、`pyelftools`。工具链未自动定位头文件和库时，可用环境变量 `ARM_CFLAGS` 追加 `-isystem` 和 `-L` 路径。

```sh
python3 benchmarks/arm.py
python3 benchmarks/arm.py --bytewise
python3 benchmarks/arm.py --slim
python3 benchmarks/arm.py --assign
# 与其它源码目录比较时，继续使用当前版本的同一份测量程序
python3 benchmarks/arm.py --src ../previous/src
```

## 构建时裁剪

通常只需调整各实例的声明。若整个项目都不用管理层或命令功能，再裁掉相应代码。

```sh
cmake -S . -B build-data -DSYNCLINK_BUILD_MANAGER=OFF -DSYNCLINK_BUILD_DIAGNOSTICS=OFF \
  -DSYNCLINK_ENABLE_CMD_TX=OFF -DSYNCLINK_ENABLE_CMD_RX=OFF \
  -DSYNCLINK_TX_PAYLOAD_SIZE=64 -DSYNCLINK_RX_PAYLOAD_SIZE=64
cmake --build build-data --parallel
ctest --test-dir build-data --output-on-failure
```

`SYNCLINK_BUILD_MANAGER` 和 `SYNCLINK_BUILD_DIAGNOSTICS` 是 CMake 选项，默认均启用。关闭它们仍可使用单链路批处理和初始化检查。命令收发开关会影响整个库，关闭后不能在单个实例中重新开启。仅令 `SYNCLINK_MAX_PENDING=0` 会改变默认实例的槽数，仍允许自定义实例分配槽。

[默认值头文件](../src/synclink_config.h)中的 `TX_PAYLOAD_SIZE`、`RX_PAYLOAD_SIZE`、`MAX_VALUE_SIZE`、`MAX_PENDING`、`CMD_WINDOW`、`CMD_ACK_TIMEOUT_MS` 和 `CMD_MAX_RETRIES` 均带 `SYNCLINK_` 前缀。全局默认的收发容量范围为 1–65273。`CMD_MAX_RETRIES` 只计重传，默认 3，对应 `max_attempts = 4`。统一使用 CMake 导出的目标可让库与应用获得一致的宏。手动构建时所有编译单元应使用同一份全局配置。

## 主机基准与测试

主机[微基准](../benchmarks/benchmark.c)对 1、8、32 个连续 ID 的 U32 字段分别测量发送、整帧接收和逐字节接收。两端通过内存复制连接。计时不包含实际物理链路的等待时间。

```sh
cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release -DSYNCLINK_BUILD_BENCHMARKS=ON
cmake --build build-bench --target synclink_bench synclink_multi_bench --config Release
./build-bench/synclink_bench
./build-bench/synclink_multi_bench
```

同一 x86-64 主机上使用 GCC 14.2、`-O3`、同一逻辑 CPU 交替运行 15 轮。下表是每帧 CPU 时间中位数，单位为 ns，左值为 v3（`9dbc15e`），右值为 v4。主机的频率与负载会影响结果。

| 字段数 | 帧长 | 全量发送 | 整帧接收 | 逐字节接收一帧 |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 12 B | 37.3 → 33.2 | 54.3 → 51.0 | 108.1 → 108.8 |
| 8 | 54 B | 183.9 → 139.8 | 294.4 → 248.3 | 498.4 → 488.3 |
| 32 | 198 B | 659.5 → 536.0 | 1049.2 → 946.8 | 1939.2 → 1902.0 |

本次主机测试中，发送和整帧接收用时缩短，逐字节调用的差异在 2.1% 以内，多次测量的变化方向并不稳定。若驱动可一次提供多字节，建议整段传入 `synclink_feed` 以减少调用开销。

[多链路基准](../benchmarks/multi_link.c)让 8 个 U32 字段在一轮内各改变两次。第一路只订阅两个值，每帧容纳一个，另两路订阅全部值，每帧分别容纳 4 个和 8 个。测试执行 50,000 轮，同时断言完整帧数和字节数。

| 策略 | 每轮帧数 | 每轮线上字节数 |
| --- | ---: | ---: |
| 每次赋值后立即发布 | 36 | 432 |
| 赋值后标记，轮末合并发布 | 5 | 138 |

在这个场景中，合并发送节约约 68% 的传输字节，只保留一轮内的最终值。需要保留中间变化时应立即发送或使用应用层事件队列。

默认 CTest 套件覆盖配置诊断、字段绑定、单链路合并、协议向量、分片和重同步、权限、时钟和请求号回绕、去重窗口参考模型、重传、最大容量及多链路短写。自定义全局资源宏时只运行适配该组合的测试。仅关闭管理层时仍运行完整核心套件。

在 Linux 上还可以用[系统字节流联调测试](../tests/test_streams.c)。伪终端和本地套接字各传输 10000 帧，分片大小不同。第二路同时发起 100 条命令，每次丢弃首次 ACK，逐条检查只写回一次、只报告一次结果，并检查静默超时。测试不需要实体硬件。

```sh
mkdir -p build
cc -std=c99 -O2 -Isrc src/*.c tests/test_streams.c -lutil -o build/streams
./build/streams
```

[CI](../.github/workflows/ci.yml)还包括文档代码编译、无效声明检查、Studio 与 C99 互测、严格 C99、ASan、UBSan、QEMU 大端测试和安装包调用。可用带 libFuzzer 的 Clang 进一步检查[随机输入分片](../tests/fuzz_feed.c)与[多链路随机投递](../tests/fuzz_manager.c)。

```sh
mkdir -p build
for target in fuzz_feed fuzz_manager; do
  clang -std=c99 -O1 -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
    -Isrc src/*.c "tests/$target.c" -o "build/$target"
  "build/$target" -runs=50000 -max_len=2048
done
```
