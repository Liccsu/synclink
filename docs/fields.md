# 字段、批处理与命令

[首页](../README.md) · [最小回环](../examples/quickstart.c) · [多链路](multi-link.md) · [配置预检](porting.md#配置预检)

每个字段绑定一个变量。初始化后，库按权限读写该变量。字段定义只需选择一种写法，收发函数可以混用。

## 两端共用一份定义

建议把编号和类型放进一个公共头文件，双方分别选择权限。C99、C11、C++11 都能使用这组宏。定义放在文件作用域。

```c
#ifndef MY_SCHEMA_H
#define MY_SCHEMA_H
#include "synclink_schema.h"

SL_FIELD(LEVEL, 1, U32);
SL_FIELD(ENABLED, 2, BOOL);
SL_STRING(TITLE, 3, 24);
SL_BYTES(BLOCK, 4, 8);
SL_FIELD(LIMIT, 5, U16);
#endif
```

以 `LEVEL` 为例，宏生成 ID 常量 `LEVEL`、类型 `LEVEL_t` 和带类型的构造函数。它不会分配变量或创建运行时注册表。标量可选 `U8`、`I8`、`U16`、`I16`、`U32`、`I32`、`U64`、`I64`、`F32`、`F64` 和 `BOOL`。字符串容量包含结尾 NUL，字节数组长度固定。

下面的代码与后面的批处理示例可放在同一份 C 文件里。这里假设公共头文件名为 `my_schema.h`。

```c
#include "my_schema.h"

SYNCLINK_DEFINE_DATA(channel, 64, 64);
static LEVEL_t level;
static ENABLED_t enabled;
static TITLE_t title;
static BLOCK_t block;
static const synclink_field_t fields[] = {
    SL_BIND(LEVEL, level, SYNCLINK_PUBLISH),
    SL_BIND(ENABLED, enabled, SYNCLINK_SUBSCRIBE),
    SL_BIND(TITLE, title, SYNCLINK_PUBLISH),
    SL_BIND(BLOCK, block, SYNCLINK_PUBLISH)
};

int start(synclink_write_fn write, void *user)
{
    return synclink_open(&channel, fields, write, user);
}

int publish(void)
{
    const uint8_t data[8] = {1, 2, 3};
    int rc = synclink_send(&channel, LEVEL, 3000);
    if (!rc) rc = synclink_send(&channel, TITLE, "ready");
    if (!rc) rc = synclink_send(&channel, BLOCK, data, sizeof(data));
    return rc;
}
```

- `SL_BIND` 在编译时检查变量类型和数组长度。传变量或数组本身，保留其整个生命周期。优先使用生成的 `LEVEL_t` 等别名。
- `synclink_send` 校验权限、类型、范围和帧容量后更新本地变量，立即发一帧。短写返回 `SYNCLINK_ERR_TX` 并保留新值，再次发送同一值也会写出。单纯修改本地变量不会触发 `on_update`。
- 已经给变量赋值时可以直接调用 `synclink_send_field(&channel, LEVEL)`。需要一次发送全部发布字段时用 `synclink_send_all`。选定一组时用 `synclink_send_fields(&channel, ids, SYNCLINK_COUNT_OF(ids))`。这两种批量接口仅发送一帧，任何一项出错都不会调用写回调。
- 对于运行时才知道的 ID，可直接构造 `synclink_value_t`，例如 `synclink_send_value(&channel, synclink_u32(id, value))`。标量构造函数遵循 C 的参数转换规则。把较宽整数传给较窄类型前，请先检查原值范围，可开启 `-Wconversion`。
- `SL_VALUE(TITLE, text)` 要求以 NUL 结尾的字符串。`SL_VALUE(BLOCK, data, n)` 要求提供有效的 `n` 字节。两者都借用指针，至少保留到调用返回。收到的字符串通过指针和长度交给命令校验回调，线上不含 NUL。

## C11 直接使用已有变量

如果只希望绑定现有变量，包含 `synclink.h` 即可。简写接收常量 ID，编译器会检查 0–255 范围。C11 的 `_Generic` 根据变量地址推导类型。

```c
#include "synclink.h"

SYNCLINK_DEFINE(channel);
static uint32_t count;
static char name[24];
static uint8_t raw[8];
static bool enabled;
static uint16_t limit;
static const synclink_field_t fields[] = {
    SL_PUBLISH(1, count),
    SL_SUBSCRIBE(2, name),
    SL_SUBSCRIBE(3, raw),
    SL_WRITABLE(4, enabled),
    SL_AUTO(5, limit, SYNCLINK_PUBLISH | SYNCLINK_WRITABLE)
};

int start(synclink_write_fn write, void *user)
{
    return synclink_open(&channel, fields, write, user);
}
```

`char[N]` 推导为 STRING，`uint8_t[N]` 为 BYTES，`bool` 为 BOOL，`uint8_t` 为 U8。指针、只读对象和不支持的数组类型会在编译时报错。需要明确指定线上类型时，可使用 C99 形式 `SYNCLINK_FIELD(1, SYNCLINK_U32, count, SYNCLINK_PUBLISH)`。初始化会检查宽度，显式类型与变量是否同宽异型由调用方负责。

## 单链路合并变更

适用于只关心最终值的状态。包含 `synclink_batch.h`，声明一个可选批次，初始化链路的方式保持不变。完整示例见 [batch.c](../examples/batch.c)。

```c
#include "synclink_batch.h"

static synclink_batch_t changes = SYNCLINK_BATCH(&channel);

int update(LEVEL_t next)
{
    return synclink_queue(&changes, LEVEL, next);
}

int end_of_cycle(void)
{
    return synclink_flush(&changes);
}
```

1. `synclink_queue` 立即更新变量，值有变化才置位。首次值与初始值相同时，可先 `synclink_send_all` 同步快照。程序直接给变量赋值后，可用 `synclink_queue_field(&changes, LEVEL)` 显式置位。
2. `synclink_flush` 只扫描待发送的批次。按字段表顺序读取最新值，按容量分帧。连续多次修改只占一位。已经置位的变量改回原值仍会发送一次。浮点数比较本机对象表示，字符串比较到终止符。
3. 短写会停止该轮输出，已成功帧的标记被清除。下一轮刷新会重试未成功字段。在写回调中再次标记刚发送的字段，该字段会留到下一轮。不要递归刷新。
4. 批次只保存标记，不保存数据副本。请先初始化业务变量。更换字段表时重新创建批次。直接发送、独立批次、管理层的待发标记互相独立，同一条链路通常只选一种合并方式。

接收端只保证每一帧通过校验后再写回。若几个字段必须同时生效，请给它们留够单帧容量并使用 `synclink_send_fields`。需要保留中间变化的事件应逐次发送或使用应用层队列。

## 发送带应答的命令

接收端只给允许修改的字段开放 `SYNCLINK_WRITABLE`。下面的接收端接受小于等于 100 的 LIMIT。若同时为 LIMIT 开放 `SYNCLINK_SUBSCRIBE`，普通 DATA 也能改写它，且不经过命令校验。

```c
#include "my_schema.h"

SYNCLINK_DEFINE(server);
static LIMIT_t limit;
static const synclink_field_t controls[] = { SL_BIND(LIMIT, limit, SYNCLINK_WRITABLE) };

static bool accept(void *user, const synclink_value_t *cmd)
{
    (void)user;
    return cmd->id == LIMIT && cmd->value.u16 <= 100;
}

int start_server(synclink_write_fn write, void *user)
{
    synclink_config_t cfg = {
        SYNCLINK_FIELDS(controls), .write = write, .user = user, .accept_command = accept
    };
    return synclink_init(&server, &cfg);
}
```

发送端无须为仅发起命令的字段分配本地变量。提供毫秒时钟和结果回调，优先处理收到的 ACK，再周期调用 `synclink_poll(&client)`。双方均通过 `synclink_feed` 接收。

```c
#include "my_schema.h"

SYNCLINK_DEFINE(client);

int start_client(synclink_write_fn write, synclink_now_ms_fn now_ms, void *user,
                 void (*result)(void *, uint32_t, uint8_t, int))
{
    synclink_config_t cfg = {
        .write = write, .now_ms = now_ms, .user = user,
        .send_commands = true, .on_result = result
    };
    return synclink_init(&client, &cfg);
}

int request_limit(LIMIT_t next, uint32_t *request)
{
    return synclink_send_command(&client, SL_VALUE(LIMIT, next), request);
}
```

默认每次等待 ACK 200 ms，最多发送 4 次，包含首发。设置 `.max_attempts = 1` 可关闭重传。首发成功只表示已交给传输层，最终结果通过 `on_result` 通知。**超时后命令仍可能已经执行**，请先回读状态。完整演示见[丢失应答与重传](../examples/demo_loopback.c)。跨重启和去重窗口的限制见[协议说明](protocol.md)。
