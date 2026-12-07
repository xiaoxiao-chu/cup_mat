/*
 * 五向摇杆驱动（驱动层）
 *
 * 电路（原理图 v1.1）：WS-1002 五向摇杆 + 电阻梯，单路 ADC 输出接 IO34（ADC1_CH6）。
 * 不同方向对应不同分压值。
 *
 * 责任：ADC 单元/通道配置与单次采样（带互斥保护，可被多个任务调用）。
 * 不负责：方向分档阈值、去抖、按键事件（这些在 input 服务）。
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化 ADC1 通道（幂等） */
esp_err_t bsp_joystick_init(void);

/** @brief 读取一次原始值（0~4095）。线程安全。 */
esp_err_t bsp_joystick_read_raw(uint16_t *out);

/** @brief 自检：约 3 秒采样并统计最小/最大值。
 *  用法：运行后按提示依次向上/下/左/右推杆、按下中键。
 *  @return ESP_OK 表示观测到明显变化（>300）；否则提示检查接线。 */
esp_err_t bsp_joystick_selftest(void);

#ifdef __cplusplus
}
#endif