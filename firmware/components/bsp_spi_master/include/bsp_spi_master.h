/*
 * 共享 SPI 总线（驱动层）
 *
 * 责任：只负责 SPI 主机总线的一次性初始化（引脚、DMA）。
 *       具体设备（Flash、屏幕）由各自的 bsp_xxx 组件挂载。
 *
 * 总线分配（与原理图 v1.1 对应）：
 *   - Flash W25Q64 使用 SPI3_HOST（本文件）
 *   - 屏幕 NV3007 计划使用 SPI2_HOST（后续批次在 screen 驱动中初始化）
 * 两者必须分属不同主机：因为屏幕没有 CS 线，若与其它设备共享总线会互相干扰。
 */
#pragma once

#include "esp_err.h"
#include "driver/spi_master.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BSP_SPI_FLASH_HOST  SPI3_HOST

/** @brief 初始化 Flash 所在 SPI 总线（幂等，只做一次） */
esp_err_t bsp_spi_flash_bus_init(void);

#ifdef __cplusplus
}
#endif