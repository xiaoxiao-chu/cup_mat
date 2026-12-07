/*
 * 音频 DAC 驱动（驱动层）——对外接口
 *
 * ESP32 内置 8-bit DAC（DAC1 = GPIO25）经 dac_continuous 输出（背后由 I2S0
 * 的 DMA 引擎自动按采样率搬运数据）；功放 FM8002A 的 SHUTDOWN 使能脚一并管理。
 *
 * 使用约定：每次播放前调用 bsp_audio_begin()，结束后调用 bsp_audio_end()；
 * bsp_audio_write() 带超时，任何情况下不会永久阻塞。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化 DAC 通道并做一次 DMA 通路自检（幂等） */
esp_err_t bsp_audio_init(uint32_t sample_rate_hz);

/** @brief 启动 DAC/DMA 输出（每次播放前调用；幂等） */
esp_err_t bsp_audio_begin(void);

/** @brief 停止 DAC/DMA 输出（播放结束或停止时调用；幂等）。注意会截断尚未播完的缓冲。 */
esp_err_t bsp_audio_end(void);

/**
 * @brief 写入 8-bit 无符号 PCM 数据（128 为静音中点）。
 *
 * 阻塞直到数据进入 DMA 环形缓冲；缓冲满时等待 DMA 归还空间。
 * 超过 BSP_AUDIO_WRITE_TIMEOUT_MS 未写入完成则返回错误，不会永久阻塞。
 */
esp_err_t bsp_audio_write(const uint8_t *data, size_t len);

/** @brief 功放使能（FM8002A SHUTDOWN 脚，高电平开） */
void bsp_audio_pa_enable(bool on);

#ifdef __cplusplus
}
#endif