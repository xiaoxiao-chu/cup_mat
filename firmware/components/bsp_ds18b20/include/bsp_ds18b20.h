/*
 * DS18B20 温度传感器驱动（驱动层）
 *
 * 接线：数据脚 DQ -> GPIO16（板级定义见 board_pins.h），外部 4.7k 上拉到 3.3V。
 * 实现：GPIO 位翻转模拟 1-Wire 单总线（标准速度），时序关键窗口用短临界区保护。
 * 未接传感器时初始化不阻塞，读取返回 ESP_ERR_NOT_FOUND。
 */
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 初始化 GPIO（开漏双向 + 内部弱上拉辅助）。幂等。 */
esp_err_t bsp_ds18b20_init(void);

/**
 * @brief 读取当前温度（摄氏）。
 * @note  阻塞约 750ms（12 位精度转换时间）。
 * @return ESP_OK；ESP_ERR_NOT_FOUND 无传感器应答；ESP_ERR_INVALID_CRC 数据校验失败
 */
esp_err_t bsp_ds18b20_read_c(float *out_c);

/** @brief 自检：读一次温度并输出日志。未接时返回 ESP_ERR_NOT_FOUND。 */
esp_err_t bsp_ds18b20_selftest(void);

#ifdef __cplusplus
}
#endif