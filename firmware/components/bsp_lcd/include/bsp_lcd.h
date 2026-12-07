/*
 * NV3007 SPI 屏幕驱动（驱动层）
 *
 * 硬件：142×428 长条屏，SPI2 总线（MOSI=23 / SCK=18），无片选，
 *       DC（数据/命令选择）=21，RST=22，背光 BL=17。
 *
 * 现状：驱动框架与基础原语已就绪（复位、命令/数据、窗口、填色、位图）。
 * NV3007 面板初始化序列需向卖家索取数据手册后填入 s_nv3007_init_cmds；
 * 在此之前自检只能验证"SPI 通路与引脚配置"，画面可能无显示。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 屏幕逻辑分辨率（默认竖向；屏幕方向由面板 MADCTL 决定，资料到位后调整） */
#define BSP_LCD_H_RES 142
#define BSP_LCD_V_RES 428

/** @brief 初始化总线与引脚并发送初始化序列（序列缺失时仅完成基础配置）。幂等。 */
esp_err_t bsp_lcd_init(void);

/** @brief 背光开关 */
void bsp_lcd_backlight(bool on);

/** @brief 全屏填充单一颜色（RGB565），用于自检可视化 */
esp_err_t bsp_lcd_fill(uint16_t color);

/** @brief 刷新一块 RGB565 位图（x/y/w/h 均需在屏幕范围内） */
esp_err_t bsp_lcd_draw_bitmap(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                              const uint16_t *data);

/** @brief 自检：初始化并依次刷红/绿/蓝/白各约 200ms。返回初始化通路状态。 */
esp_err_t bsp_lcd_selftest(void);

#ifdef __cplusplus
}
#endif