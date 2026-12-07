/*
 * DS18B20 数据换算（纯逻辑）
 */
#include "ds18b20_convert.h"

uint8_t ds18b20_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];
        for (int k = 0; k < 8; k++) {
            const uint8_t mix = (uint8_t)((crc ^ b) & 0x01);
            crc >>= 1;
            if (mix) {
                crc ^= 0x8C;
            }
            b >>= 1;
        }
    }
    return crc;
}

float ds18b20_raw_to_c(uint8_t lsb, uint8_t msb)
{
    const int16_t raw = (int16_t)((uint16_t)msb << 8 | lsb);
    return (float)raw * 0.0625f;
}