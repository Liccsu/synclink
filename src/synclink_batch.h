/* 可选的单链路变更合并。直接发送及普通接收无需包含本头文件。 */
#ifndef SYNCLINK_BATCH_H
#define SYNCLINK_BATCH_H

#include "synclink.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 内部标记。按 ID 置位，不保存业务数据副本。 */
typedef struct {
    uint8_t dirty[32];
    bool pending;
} synclink_changes_t;

typedef struct {
    synclink_t *link;
    synclink_changes_t changes;
} synclink_batch_t;

/* 用 synclink_batch_t batch = SYNCLINK_BATCH(&link) 绑定一条链路。
 * 可在初始化之前声明。更换链路配置时重新创建批次，避免沿用旧字段标记。 */
#define SYNCLINK_BATCH(sl) { (sl), { {0}, false } }

/* 更新本地变量，仅在值改变时标记。也可以使用 synclink_schema.h 的 synclink_queue。 */
int synclink_queue_value(synclink_batch_t *batch, synclink_value_t value);

/* 直接赋值后可手动标记，也可用于首次同步值未变化的字段。 */
int synclink_queue_field(synclink_batch_t *batch, uint8_t id);

/* 按字段表顺序尽量合帧，超出容量时拆帧。短写保留未成功的标记。 */
int synclink_flush(synclink_batch_t *batch);

#ifdef __cplusplus
}
#endif
#endif
