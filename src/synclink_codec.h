#ifndef SYNCLINK_CODEC_H
#define SYNCLINK_CODEC_H

#include "synclink_config.h"
#include "synclink_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 帧 = 00 COBS(TYPE | BODY | CRC16-LE) 00。n 为正文长度，0..65273。 */
#define SYNCLINK_FRAME_SIZE(n) ((n) + 6u + ((n) + 3u) / 254u)

/* 编码时可先把正文放在 out + SYNCLINK_BODY_OFFSET(正文容量)，原地封帧。 */
#define SYNCLINK_BODY_OFFSET(n) (3u + ((n) + 3u) / 254u)

typedef struct {
    uint16_t used;
    bool receiving;
    bool active;
} synclink_decoder_state_t;

/* 直接使用编解码器时的默认存储。链路内部按各自容量分配。 */
typedef struct {
    synclink_decoder_state_t state;
    uint8_t buffer[SYNCLINK_FRAME_SIZE(SYNCLINK_RX_PAYLOAD_SIZE) - 2u];
} synclink_decoder_t;

/* body 只在回调期间有效。回调返回 SYNCLINK_OK 或具体错误。 */
typedef int (*synclink_frame_cb)(void *user, synclink_frame_type_t type,
                                 const uint8_t *body, size_t len);

/* 除上述原地封帧方式外，body 与 out 不得重叠。capacity 至少为 FRAME_SIZE(len)。 */
int synclink_encode_frame(uint8_t *out, size_t capacity, synclink_frame_type_t type,
                          const uint8_t *body, size_t len, size_t *written);

/* 初始化解码器或丢弃未完成的帧。也可用 {0} 初始化。 */
void synclink_decoder_reset(synclink_decoder_t *decoder);

/* 可一次喂任意长度。返回第一处错误，仍处理本批后续帧。 */
int synclink_decoder_feed(synclink_decoder_t *decoder, const uint8_t *data, size_t len,
                          synclink_frame_cb callback, void *user);

#ifdef __cplusplus
}
#endif
#endif
