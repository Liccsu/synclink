/**
 * synclink.h - 数据同步层（对外主接口）
 *
 * 两端对称使用：各自登记字段表，发送侧从字段指针读值打包，接收侧按 ID 写回镜像。
 *
 *   GD32 端: 登记运行数据字段 -> synclink_send_field/synclink_send_all 同步给 ESP32。
 *            登记可写字段并设 on_command 回调，处理 ESP32 下发的命令。
 *   ESP32 端: 登记同名字段作镜像，feed 收到的 DATA 自动写回；
 *             synclink_send_command 下发命令，靠 ACK+重传保证可靠，synclink_poll 驱动重传。
 *
 * 集成步骤：
 *   1. 实现 synclink_transport_t 的 write / now_ms，调用 synclink_init。
 *   2. synclink_register_field 登记需要同步/可被设置的字段。
 *   3. 在串口接收处调用 synclink_feed 喂字节。
 *   4. 周期调用 synclink_poll（仅命令发起端需要，用于重传）。
 */
#ifndef SYNCLINK_H
#define SYNCLINK_H

#include "synclink_types.h"
#include "synclink_config.h"
#include "synclink_transport.h"
#include "synclink_codec.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 字段表项：描述一个可同步/可设置的数据 */
typedef struct {
    uint8_t          id;       /* 字段唯一 ID */
    synclink_dtype_t dtype;    /* 数据类型 */
    void            *ptr;      /* 指向实际存储（发送时读、接收时写） */
    uint8_t          max_len;  /* STRING 的缓冲容量（含终止符）；定长类型忽略 */
    uint8_t          used;     /* 槽位是否已占用 */
} synclink_field_t;

/* 待确认命令项（命令发起端用） */
typedef struct {
    uint8_t  seq;        /* 命令序列号 */
    uint8_t  retries;    /* 已重传次数 */
    uint8_t  used;       /* 槽位是否在途 */
    uint16_t frame_len;  /* 已编码帧长度（重传直接复用） */
    uint32_t sent_ms;    /* 上次发送时刻 */
    uint8_t  frame[SYNCLINK_FRAME_OVERHEAD + SYNCLINK_TLV_HEADER + SYNCLINK_MAX_STRING_LEN];
} synclink_pending_t;

struct synclink_s;

/* DATA 字段写回后的通知回调（接收端，可选）。值已写入字段 ptr */
typedef void (*synclink_on_data_fn)(struct synclink_s *sl, uint8_t id);

/**
 * CMD 命令处理回调（命令接收端，可选）。返回 ACK 状态码决定是否应用并回传结果。
 * 返回 SYNCLINK_ACK_OK 时由内部把 value 写入字段；其它状态码则不写入。
 * 若未注册此回调，收到合法命令默认写入并回 SYNCLINK_ACK_OK。
 * @param value/len 命令携带的值（STRING 时不含终止符）
 */
typedef synclink_ack_status_t (*synclink_on_command_fn)(struct synclink_s *sl,
                                                        uint8_t id, synclink_dtype_t dtype,
                                                        const uint8_t *value, uint8_t len);

/* 命令 ACK 回调（命令发起端，可选）。status 见 synclink_ack_status_t */
typedef void (*synclink_on_ack_fn)(struct synclink_s *sl, uint8_t seq, uint8_t status);

/* 命令最终失败回调（命令发起端，可选）：重传耗尽仍未收到 ACK */
typedef void (*synclink_on_cmd_fail_fn)(struct synclink_s *sl, uint8_t seq);

/* 配置：可选回调集合（不需要的置 NULL） */
typedef struct {
    synclink_on_data_fn     on_data;
    synclink_on_command_fn  on_command;
    synclink_on_ack_fn      on_ack;
    synclink_on_cmd_fail_fn on_cmd_fail;
} synclink_config_t;

/* synclink 实例。整体静态分配，无动态内存 */
typedef struct synclink_s {
    synclink_transport_t transport;
    synclink_config_t    cfg;
    synclink_decoder_t   decoder;
    synclink_field_t     fields[SYNCLINK_MAX_FIELDS];
    synclink_pending_t   pending[SYNCLINK_MAX_PENDING];
    uint8_t              next_seq; /* 命令序列号分配器 */
} synclink_t;

/* 初始化实例。transport.write/now_ms 必须非空。cfg 可为 NULL（全部回调置空） */
int synclink_init(synclink_t *sl, const synclink_config_t *cfg,
                  const synclink_transport_t *transport);

/**
 * 登记字段。
 * @param max_len STRING 类型的缓冲容量（含 '\0'），定长类型传 0。
 * @return SYNCLINK_OK 或 SYNCLINK_ERR_FULL/DUP_ID/RANGE/NULL
 */
int synclink_register_field(synclink_t *sl, uint8_t id, synclink_dtype_t dtype,
                            void *ptr, uint8_t max_len);

/* 打包单个字段为 DATA 帧并发送 */
int synclink_send_field(synclink_t *sl, uint8_t id);

/* 打包所有已登记字段为一个 DATA 帧并发送（全量同步/心跳） */
int synclink_send_all(synclink_t *sl);

/**
 * 下发一条命令（命令发起端）。登记到 pending 表，靠 ACK+重传保证可靠。
 * @param val/len 命令值；STRING 时 len 为字符串长度（不含 '\0'），定长类型 len 须与类型匹配
 * @return >=0 为分配的 seq；<0 为 SYNCLINK_ERR_*
 */
int synclink_send_command(synclink_t *sl, uint8_t id, synclink_dtype_t dtype,
                          const void *val, uint8_t len);

/* 喂入串口收到的字节，驱动解析与分发 */
void synclink_feed(synclink_t *sl, const uint8_t *data, uint16_t len);

/* 周期调用：检查 pending 命令超时并重传，重传耗尽触发 on_cmd_fail */
void synclink_poll(synclink_t *sl);

/* 返回在途（未确认）命令数量。用于测试/诊断 */
uint8_t synclink_pending_count(const synclink_t *sl);

/* 工具：返回某 DTYPE 的固定字节宽度；STRING 返回 0（变长） */
uint8_t synclink_dtype_size(synclink_dtype_t dtype);

#ifdef __cplusplus
}
#endif

#endif /* SYNCLINK_H */
