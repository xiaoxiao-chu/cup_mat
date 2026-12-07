/*
 * BLE 帧编解码与流式重组（纯逻辑，可主机端单元测试）
 *
 * 为什么需要"流式重组"：ATT 单次写入受 MTU 限制（通常 244 字节），
 * 而一帧最长 255 字节，且 App 可能连续写入，到达回调的数据可能是
 * 半帧、一帧、或多帧粘连。这里统一缓存并切帧。
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "ble_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  version;
    uint8_t  cmd;
    uint8_t  seq;
    uint16_t payload_len;
    uint8_t  payload[BLE_FRAME_MAX_PAYLOAD];
} ble_frame_t;

/**
 * @brief 编码一帧。
 * @return 写入 out 的字节数；缓冲不足返回 0。
 */
size_t ble_frame_encode(uint8_t *out, size_t cap, uint8_t cmd, uint8_t seq,
                        const void *payload, uint16_t len);

/**
 * @brief 尝试从缓冲头部解析一帧。
 * @return >0 完整帧总长；0 数据不完整；-1 帧损坏（调用方应丢弃首字节重新同步）。
 */
int ble_frame_parse(const uint8_t *buf, size_t len, ble_frame_t *out);

/* 流式重组器 */
typedef struct {
    uint8_t buf[1024];
    size_t  len;
} ble_stream_t;

/**
 * @brief 喂入一段数据，输出一个完整帧。
 * @return 1 解析出一帧（out 有效）；0 需要更多数据；-1 丢弃了损坏数据（重同步）。
 */
int ble_stream_feed(ble_stream_t *s, const uint8_t *data, size_t n, ble_frame_t *out);

#ifdef __cplusplus
}
#endif