/**
 * synclink_config.h - 编译期配置
 *
 * 所有资源均为静态分配，大小由本文件决定。移植时按目标平台 RAM 调整。
 * 集成到现有工程时，可在编译器命令行用 -D 覆盖这些宏，或直接修改本文件。
 */
#ifndef SYNCLINK_CONFIG_H
#define SYNCLINK_CONFIG_H

/* 字段表最大字段数（发送/接收两端各自登记） */
#ifndef SYNCLINK_MAX_FIELDS
#define SYNCLINK_MAX_FIELDS 32
#endif

/* 单个字符串字段最大字节数（不含结尾 '\0'）。受协议 VLEN(1字节) 限制，<= 255 */
#ifndef SYNCLINK_MAX_STRING_LEN
#define SYNCLINK_MAX_STRING_LEN 64
#endif

/* 发送帧 payload 缓冲区大小（字节）。须容纳 send_all 时所有字段的 TLV 总和 */
#ifndef SYNCLINK_TX_PAYLOAD_SIZE
#define SYNCLINK_TX_PAYLOAD_SIZE 512
#endif

/* 接收帧 payload 缓冲区大小（字节）。须 >= 对端单帧最大 payload */
#ifndef SYNCLINK_RX_PAYLOAD_SIZE
#define SYNCLINK_RX_PAYLOAD_SIZE 512
#endif

/* 待确认命令（pending）表大小：同时在途、未收到 ACK 的命令上限 */
#ifndef SYNCLINK_MAX_PENDING
#define SYNCLINK_MAX_PENDING 8
#endif

/* 命令重传：单条命令最大重传次数（不含首发） */
#ifndef SYNCLINK_CMD_MAX_RETRIES
#define SYNCLINK_CMD_MAX_RETRIES 3
#endif

/* 命令重传：等待 ACK 的超时时间（毫秒），超时未确认则重传 */
#ifndef SYNCLINK_CMD_ACK_TIMEOUT_MS
#define SYNCLINK_CMD_ACK_TIMEOUT_MS 200
#endif

#endif /* SYNCLINK_CONFIG_H */
