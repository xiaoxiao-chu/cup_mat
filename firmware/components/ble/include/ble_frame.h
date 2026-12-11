/*
 * BLE 帧编解码、流式重组与数据块解析（纯逻辑，可主机端单元测试）
 *
 * 与 App 的 BleProtocolCodec 字节级一致；接收侧需容忍半帧/粘包/杂散字节。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ble_proto.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  type;
    uint16_t req_id;
    uint16_t payload_len;
    uint8_t  payload[BLE_FRAME_MAX_PAYLOAD];
} ble_frame_t;

/** @brief CRC16-CCITT（0xFFFF / 0x1021），与 App 的 computeCrc16Ccitt 一致。 */
uint16_t ble_crc16(const uint8_t *data, size_t len);

/**
 * @brief 编码一帧。
 * @return 写入字节数；缓冲不足或载荷超限返回 0。
 */
size_t ble_frame_encode(uint8_t *out, size_t cap, uint8_t type, uint16_t req_id,
                        const void *payload, uint16_t len);

/**
 * @brief 尝试从缓冲头部解析一帧。
 * @return >0 帧总长；0 数据不完整；-1 损坏（调用方应丢弃首字节重同步）。
 */
int ble_frame_parse(const uint8_t *buf, size_t len, ble_frame_t *out);

/* 流式重组器（接收写入可能被拆成多次） */
typedef struct {
    uint8_t buf[BLE_FRAME_MAX_PAYLOAD + BLE_FRAME_OVERHEAD + 512];
    size_t  len;
} ble_stream_t;

/**
 * @brief 喂入数据并尝试输出一帧（调用方循环调用直至返回 0）。
 * @return 1 输出一帧；0 需要更多数据；-1 丢弃了损坏数据。
 */
int ble_stream_feed(ble_stream_t *s, const uint8_t *data, size_t n, ble_frame_t *out);

/* 数据块帧载荷（DATA_CHUNK）：[taskIdLen:1][taskId][sequence:4][offset:4][dataLen:2][data]
 * 多字节字段大端；data 指向 frame->payload 内部，不拷贝。 */
typedef struct {
    char        task_id[33];
    uint32_t    sequence;
    uint32_t    offset;
    uint16_t    data_len;
    const uint8_t *data;
} ble_data_chunk_t;

/** @brief 解析 DATA_CHUNK 帧载荷。 */
esp_err_t ble_frame_parse_data_chunk(const ble_frame_t *f, ble_data_chunk_t *out);

#ifdef __cplusplus
}
#endif