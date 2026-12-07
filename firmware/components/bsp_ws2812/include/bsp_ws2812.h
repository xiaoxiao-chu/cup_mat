/*
 * WS2812 灯珠驱动（驱动层）
 *
 * 芯片：WS2812（GRB 顺序，单线协议，每个灯 24 bit）。
 * 资源：使用 ESP32 RMT 发送（10MHz 分辨率，0.1µs/刻度）。
 * 责任：初始化 RMT 信道、缓存像素、刷新发送、自检。
 * 不负责：灯效语义（彩虹/呼吸/提醒闪烁由 light 服务决定）。
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化（RMT 信道 + 编码器）。led_count ≤ BOARD_WS2812_COUNT */
esp_err_t bsp_ws2812_init(uint32_t led_count);

/** @brief 设置单个灯的颜色（0~255）；需调用 bsp_ws2812_refresh 才生效 */
void bsp_ws2812_set_pixel(uint32_t index, uint8_t r, uint8_t g, uint8_t b);

/** @brief 设置所有灯为同一颜色 */
void bsp_ws2812_set_all(uint8_t r, uint8_t g, uint8_t b);

/** @brief 把缓存内容发送到灯珠（阻塞到发送完成 + 锁存间隔） */
esp_err_t bsp_ws2812_refresh(void);

/** @brief 自检：红→绿→蓝→白→灭（每色 300ms，肉眼确认灯珠工作）。
 *  @return ESP_OK 表示数据已成功发送（是否发光需人工确认）。 */
esp_err_t bsp_ws2812_selftest(void);

#ifdef __cplusplus
}
#endif