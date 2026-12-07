/*
 * DS18B20 数据换算（纯逻辑，可主机端单元测试）
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Dallas/Maxim CRC8（多项式 0x31 的反射实现，查表系数 0x8C）。 */
uint8_t ds18b20_crc8(const uint8_t *data, size_t len);

/** @brief 暂存器前两字节（LSB, MSB）→ 摄氏温度（分辨率 0.0625°C）。 */
float ds18b20_raw_to_c(uint8_t lsb, uint8_t msb);

#ifdef __cplusplus
}
#endif