/*
 * PCM 格式转换（voice 组件内部模块，纯函数，可主机端单元测试）
 *
 * 16bit 有符号 PCM -> 8bit 无符号（128 为中点）并做数字音量衰减。
 * 转换关系：先按音量缩放幅度，再取高 8 位并加中点偏移，与 DAC 的无符号
 * 8 位格式对齐（ESP32 内置 DAC：0 -> 0V，128 -> VDD/2，255 -> VDD）。
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 16bit 有符号 -> 8bit 无符号（带音量衰减）。
 *
 * @param in          输入采样（小端 16bit 有符号）
 * @param count       采样个数
 * @param vol_percent 音量 0~100（0 = 全静音，输出恒为 128；>100 按 100 处理）
 * @param out         输出缓冲（count 字节）
 */
void pcm16_to_u8_volume(const int16_t *in, size_t count, uint8_t vol_percent, uint8_t *out);

#ifdef __cplusplus
}
#endif