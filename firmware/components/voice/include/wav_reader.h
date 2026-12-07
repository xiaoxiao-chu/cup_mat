/*
 * WAV 文件解析（voice 组件内部模块，不对外）
 *
 * 职责：在一段内存中的 WAV 数据上定位 PCM 数据区，并给出格式参数。
 * 规则：只认标准 RIFF/WAVE；所有长度字段做越界检查，异常一律拒绝。
 * 格式是否符合播放要求（PCM/单声道/16bit/采样率）由调用方校验。
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *pcm;          /* PCM 数据区首地址（指向 buf 内部，不做拷贝） */
    size_t         pcm_bytes;    /* PCM 数据区字节数 */
    uint16_t       format;       /* 1 = PCM（未压缩） */
    uint16_t       channels;     /* 声道数 */
    uint32_t       sample_rate;  /* 采样率 Hz */
    uint16_t       bits_per_sample; /* 位深 */
} wav_info_t;

/**
 * @brief 解析 WAV 头，定位 PCM 数据区。
 *
 * @param buf 完整 WAV 数据（至少包含全部头部与数据区）
 * @param len 数据长度（字节）
 * @param out 解析结果
 * @return ESP_OK 成功；ESP_ERR_INVALID_RESPONSE 非 RIFF/WAVE；
 *         ESP_ERR_INVALID_SIZE 长度字段越界或 fmt 块过短；ESP_ERR_NOT_FOUND 缺 fmt/data 块
 */
esp_err_t wav_parse(const uint8_t *buf, size_t len, wav_info_t *out);

/* 流式解析结果：只定位 data 区在文件中的偏移与长度，不要求数据在缓冲内
 * （用于从存储文件流式播放：先读文件头，再按偏移跳过并分块读取 PCM） */
typedef struct {
    uint16_t format;
    uint16_t channels;
    uint32_t sample_rate;
    uint16_t bits_per_sample;
    uint32_t data_offset; /* data 区相对 WAV 起始的字节偏移 */
    uint32_t data_len;    /* PCM 数据字节数 */
} wav_stream_info_t;

/**
 * @brief 解析 WAV 头部（流式）：chunk 头必须在 buf 内，data 内容不必。
 * @return ESP_OK 成功；ESP_ERR_INVALID_SIZE 头部截断或 chunk 头不完整；
 *         ESP_ERR_NOT_FOUND 未找到 fmt/data；ESP_ERR_INVALID_RESPONSE 非 RIFF/WAVE
 */
esp_err_t wav_parse_stream(const uint8_t *buf, size_t len, wav_stream_info_t *out);

#ifdef __cplusplus
}
#endif