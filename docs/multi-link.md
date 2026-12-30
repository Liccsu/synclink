# 多条链路共用字段

[首页](../README.md) · [可运行示例](../examples/multi_link.c) · [配置与容量](performance.md) · [收发约定](porting.md)

每条独立字节流对应一个实例。各实例独占接收分片、发送缓冲、请求号、重传记录和去重窗口。两个对端都可以使用请求号 1。输入必须根据来源送到对应实例，框架不会猜测输入属于哪一路。

如果两路业务完全独立，分别用 `synclink_feed`、`synclink_send_field` 和 `synclink_poll` 即可。以下示例给两路配置不同的权限，由管理层统一处理待发变更、重传、心跳和在线状态。

## 第一步，共用字段并收窄权限

```c
#include "synclink_manager.h"
#include "synclink_schema.h"

SL_FIELD(VALUE, 1, U32);
SL_FIELD(LIMIT, 2, U32);
enum { VIEW, EDIT };
static VALUE_t value;
static LIMIT_t limit;
static const synclink_field_t fields[] = {
    SL_BIND(VALUE, value, SYNCLINK_PUBLISH),
    SL_BIND(LIMIT, limit, SYNCLINK_PUBLISH | SYNCLINK_WRITABLE)
};
static const uint8_t view_access[] = {
    [VALUE] = SYNCLINK_PUBLISH
};

SYNCLINK_DEFINE_PUBLISHER(view, 32);
SYNCLINK_DEFINE(edit);
static synclink_peer_t peers[] = {
    [VIEW] = {.link = &view},
    [EDIT] = {.link = &edit, .heartbeat_ms = 250, .offline_ms = 1000}
};
static synclink_manager_t manager;
```

权限表的下标是**字段 ID**，不随字段表的排列顺序改变。省略 `SYNCLINK_ACCESS` 会采用字段表声明的全部权限。指定权限表后，未列出的 ID、值为 0 的项和超出权限表长度的 ID 均不开放。越权和不存在的非零条目会在初始化时被拒绝。

| 本端权限 | 效果 |
| --- | --- |
| `SYNCLINK_PUBLISH` | 允许本端把字段发送给该对端 |
| `SYNCLINK_SUBSCRIBE` | 允许该对端的 DATA 更新本端字段 |
| `SYNCLINK_WRITABLE` | 允许该对端通过 CMD 请求写入本端字段 |

这里 VIEW 只能接收本端发布的 VALUE。EDIT 可以收到 VALUE 和 LIMIT，还可以通过命令修改 LIMIT。权限由应用本地配置，线上无需额外的订阅协商。不同链路也可以使用完全不同的字段表，按 ID 发布时各自读取本链路对应的变量。

## 第二步，接入各自的传输和时钟

```c
int connect_links(synclink_write_fn send_view, void *view_io,
                  synclink_write_fn send_edit, void *edit_io,
                  synclink_now_ms_fn now_ms)
{
    synclink_config_t a = {
        SYNCLINK_FIELDS(fields), SYNCLINK_ACCESS(view_access),
        .write = send_view, .user = view_io
    };
    synclink_config_t b = {
        SYNCLINK_FIELDS(fields), .write = send_edit, .user = edit_io, .now_ms = now_ms,
        .ack_timeout_ms = 80, .max_attempts = 2
    };
    int rc = synclink_init(&view, &a);
    if (!rc) rc = synclink_init(&edit, &b);
    if (!rc) rc = synclink_manage(&manager, peers);
    return rc;
}
```

两个 `write` 可以是完全不同的函数，也可以复用一个函数并用 `user` 选择输出队列。这里 VIEW 不需要时钟。EDIT 最多发送两次命令，每次等待 ACK 80 ms。`heartbeat_ms` 和 `offline_ms` 相互独立，可以分别设为 0 关闭。

管理器首次使用前须清零。这里的 `static` 已保证零初始化，局部变量请写 `synclink_manager_t manager = {0};`。`synclink_manage` 接收数组本身，动态长度可用 `synclink_manager_init(&manager, peers, count)`。每条链路只能加入一个管理器。登记失败不会留下部分绑定。

管理器借用可写的 `peers` 数组。不要复制实例或在运行中更换数组。回收数组或重新初始化链路前，调用 `synclink_manager_deinit(&manager)`。解除管理会清除待发标记和在线状态，保留链路的半帧、在途命令与去重历史。若要重建整个会话，先停止驱动、处理在途结果和缓冲中的旧帧，再重新初始化链路与管理器。

## 第三步，收字节、标记变更、周期处理

```c
int receive_edit(const uint8_t *data, size_t len)
{
    return synclink_feed(&edit, data, len);
}

int set_value(uint32_t next)
{
    return synclink_set(&manager, VALUE, next);
}

int service_links(void)
{
    return synclink_process(&manager);
}
```

每轮先处理已到达的输入，再调用 `service_links`。处理周期应明显短于最小 ACK 超时、心跳间隔和离线阈值。管理器会为每个实例调用 `synclink_poll`，无需再单独轮询。

- **立即发布**用 `synclink_publish(&manager, VALUE)` 或 `synclink_publish_all(&manager)`。仅对有发布权限的链路写出，跳过空集合。若指定 ID 没有任何发布目标，单字段发布和标记均返回 `SYNCLINK_ERR_NOT_FOUND`。
- **一次赋值，多路合并**用 `synclink_set`。本地变量立即更新，值改变时标记所有允许发布的链路。同一 ID 的发布方需绑定同一个变量、相同类型和容量。存在冲突返回 `SYNCLINK_ERR_CONFLICT`。在所有目标都能容纳单个值后才写回，失败不会修改变量。需要首帧快照时调用 `synclink_publish_all`。
- **直接写变量后**用 `synclink_mark_changed` 标记。库不会拦截 C 变量赋值或保存变量副本。反复标记只占一个位，下次处理时读取最新值。若希望把收到的更新转给其它对端，可在 `on_update` 中标记，注意避免相互回传形成循环。
- **命令只针对指定对端**，例如 `synclink_send_command(&edit, synclink_u32(7, 42), NULL)`。需要对端为 ID 7 开放写权限。本地发布权限表不控制对端的写权限。
- **按链路检查错误**。统一操作返回首个错误，但会继续处理其余链路。用 `peers[i].status` 定位最近一次发布或处理的出错链路。接收错误由 `synclink_feed` 返回，命令最终结果由 `on_result` 通知。

## 短写、离线和并发

| 情况 | 管理层行为 |
| --- | --- |
| 字段总和超出发送容量 | 按本端字段表顺序自动分帧，每帧独立提交。必须同时更新的一组字段需能装入一帧，可直接使用 `synclink_send_fields`。 |
| 某个字段单独也放不下，或值非法 | 报告错误，保留该字段已有的标记，继续发送当前链路上其它可编码字段。 |
| 某一帧短写 | 停止本次该链路的批量发布。下次 `process` 仅重试仍有标记的字段，成功的链路和已成功的帧不会被重复排队。 |
| 直接调用 `publish` 或 `publish_all` | 成功会消除相应的旧标记。失败只保留已有的标记，若要自动再次尝试，应先使用 `synclink_set` 或 `synclink_mark_changed`。 |
| `write` 返回整帧长度 | 该帧已交给本地传输层。DATA 没有远端 ACK。需容忍丢帧时可周期发布全量快照，需确认结果时使用命令。 |

启用 `offline_ms` 后，`online` 初始为 `false`。收到完整有效的 DATA、CMD 或 ACK 后转为 `true`，静默达到阈值后由 `process` 改回 `false`。CRC 错误、半帧、非法正文和未启用的帧类型不会刷新计时。可选的 `on_state(user, online)` 只在状态变化时调用。`synclink_feed` 会在每个完整帧分发时更新在线状态，混有坏帧的一批输入也不会漏掉好帧。

心跳是向对端发送的空 DATA。要在本端监测静默，需确保**对端也会定期发送**。仅在本端发心跳不会使本端上线。在线状态不拦截发布或命令，应用可据此决定是否继续发送。

每组链路由一个执行上下文串行驱动。`write` 建议整帧入队后立即返回，长时间阻塞会拖慢其它链路。回调中可标记字段，避免递归调用 `process` 或 `publish`。跨任务共享变量时，由应用负责同步。若多个对端共用一条物理总线，应由外层完成寻址、仲裁和分流，再把每路字节交给相应的实例。
