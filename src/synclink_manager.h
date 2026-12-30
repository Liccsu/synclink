/* 可选的多链路管理层。单链路应用只需 synclink.h 和核心源文件。 */
#ifndef SYNCLINK_MANAGER_H
#define SYNCLINK_MANAGER_H

#include "synclink_batch.h"

#if SYNCLINK_ENABLE_MANAGER

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    synclink_t *link;       /* 已初始化的独立链路 */
    uint32_t offline_ms;    /* 0 不监测。有效帧使链路上线，静默超时后离线 */
    uint32_t heartbeat_ms;  /* 0 不发送周期心跳 */
    void (*on_state)(void *user, bool online); /* 可选，沿用本链路的 user */

    /* 初始化后只读。status 是最近一次发布或 process 在本链路上的首个错误。 */
    int status;
    uint32_t last_rx_ms;
    bool online;

    /* 管理层私有状态 */
    synclink_changes_t changes;
    synclink_route_t route;
    uint32_t last_heartbeat_ms;
} synclink_peer_t;

typedef struct {
    synclink_peer_t *peers;
    size_t count;
    bool busy;
} synclink_manager_t;

/* manager 首次使用前须清零。借用 peers 数组，每个实例只能登记一次。
 * 管理期间照常调用 synclink_feed。重新初始化链路或回收数组前须先解除管理。 */
int synclink_manager_init(synclink_manager_t *manager, synclink_peer_t *peers, size_t count);

#define synclink_manage(manager, peers) \
    synclink_manager_init((manager), (peers), SYNCLINK_COUNT_OF(peers))

/* 解除整组绑定，丢弃管理层的待发标记，不干预链路的命令和接收状态。 */
int synclink_manager_deinit(synclink_manager_t *manager);

/* 立即向允许发布的链路发送。全量发布按各自的容量自动分帧，跳过空集合。
 * 一个链路失败仍会处理其它链路，返回首个错误。 */
int synclink_publish(synclink_manager_t *manager, uint8_t id);
int synclink_publish_all(synclink_manager_t *manager);

/* 所有可发布此 ID 的链路必须绑定同一个变量。类型、范围和各路容量通过后
 * 才更新变量，按实际变化标记。不会回调 on_update，也不会立即发送。 */
int synclink_set_value(synclink_manager_t *manager, synclink_value_t value);
/* 合并同一字段的多次修改。process 发布调用时的最新值，只保留未成功的标记。
 * 可在业务回调中标记，禁止递归调用 process 或 publish。 */
int synclink_mark_changed(synclink_manager_t *manager, uint8_t id);
int synclink_process(synclink_manager_t *manager);

#ifdef __cplusplus
}
#endif
#endif /* SYNCLINK_ENABLE_MANAGER */
#endif
