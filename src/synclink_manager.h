/* 可选的多链路管理层。单链路应用只需 synclink.h 和核心源文件。 */
#ifndef SYNCLINK_MANAGER_H
#define SYNCLINK_MANAGER_H

#include "synclink.h"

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
    bool pending;
    uint8_t dirty[32];
    uint32_t last_heartbeat_ms;
} synclink_peer_t;

typedef struct {
    synclink_peer_t *peers;
    size_t count;
    bool busy;
} synclink_manager_t;

/* 借用 peers 数组。同一实例不能重复登记。链路、数组和用户上下文均须持续有效。 */
int synclink_manager_init(synclink_manager_t *manager, synclink_peer_t *peers, size_t count);

/* 按输入来源分流，开启在线监测时请通过此函数接收，包括 ACK。 */
int synclink_peer_feed(synclink_peer_t *peer, const uint8_t *data, size_t len);

/* 立即向允许发布的链路发送。全量发布按各自的容量自动分帧，跳过空集合。
 * 一个链路失败仍会处理其它链路，返回首个错误。 */
int synclink_publish(synclink_manager_t *manager, uint8_t id);
int synclink_publish_all(synclink_manager_t *manager);

/* 合并同一字段的多次修改。process 发布调用时的最新值，只保留未成功的标记。
 * 可在业务回调中标记，禁止递归调用 process 或 publish。 */
int synclink_mark_changed(synclink_manager_t *manager, uint8_t id);
int synclink_process(synclink_manager_t *manager);

#ifdef __cplusplus
}
#endif
#endif
