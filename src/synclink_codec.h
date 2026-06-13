/**
 * synclink_codec.h - 帧编解码与接收状态机
 *
 * 编码: 把 (type, seq, payload) 打包成完整帧字节流。
 * 解码: 喂入任意字节流，按状态机识别帧、校验 CRC，整帧就绪时回调上层。
 *       具备重同步能力：坏帧/丢字节不会卡死，自动重新寻找帧头。
 */
#ifndef SYNCLINK_CODEC_H
#define SYNCLINK_CODEC_H

#include "synclink_types.h"
#include "synclink_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * 整帧就绪回调。payload 指向解析器内部缓冲，仅在回调期间有效，需立即处理或拷贝。
 * @param user    透传 synclink_decoder_init 的 user
 * @param type    帧类型
 * @param seq     帧序列号
 * @param payload payload 起始（len 为 0 时可为任意值，不应解引用）
 * @param len     payload 字节数
 */
typedef void (*synclink_frame_cb)(void *user, synclink_frame_type_t type,
                                  uint8_t seq, const uint8_t *payload, uint16_t len);

/* 接收状态机当前阶段 */
typedef enum {
    SL_RX_SOF0 = 0, /* 等待 0xAA */
    SL_RX_SOF1,     /* 等待 0x55 */
    SL_RX_TYPE,
    SL_RX_SEQ,
    SL_RX_LEN_LO,
    SL_RX_LEN_HI,
    SL_RX_PAYLOAD,
    SL_RX_CRC_LO,
    SL_RX_CRC_HI
} synclink_rx_state_t;

/* 接收解析器状态。内部使用，调用方只需分配并 init */
typedef struct {
    synclink_rx_state_t state;
    uint8_t  type;
    uint8_t  seq;
    uint16_t len;          /* 期望 payload 长度 */
    uint16_t idx;          /* 已收 payload 字节数 */
    uint16_t rx_crc;       /* 收到的 CRC */
    uint8_t  payload[SYNCLINK_RX_PAYLOAD_SIZE];
    synclink_frame_cb cb;
    void    *user;
} synclink_decoder_t;

/**
 * 编码一帧到 out 缓冲。
 * @param out      输出缓冲
 * @param out_size out 容量
 * @param type     帧类型
 * @param seq      序列号
 * @param payload  payload 数据（len 为 0 时可传 NULL）
 * @param len      payload 长度
 * @return 写入的总字节数；缓冲不足返回 SYNCLINK_ERR_OVERFLOW，参数错返回 SYNCLINK_ERR_*
 */
int synclink_encode_frame(uint8_t *out, uint16_t out_size,
                          synclink_frame_type_t type, uint8_t seq,
                          const uint8_t *payload, uint16_t len);

/* 初始化解析器。cb 为整帧就绪回调，user 透传给回调 */
void synclink_decoder_init(synclink_decoder_t *dec, synclink_frame_cb cb, void *user);

/* 喂入接收字节，逐字节驱动状态机，整帧就绪时调用 cb */
void synclink_decoder_feed(synclink_decoder_t *dec, const uint8_t *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* SYNCLINK_CODEC_H */
