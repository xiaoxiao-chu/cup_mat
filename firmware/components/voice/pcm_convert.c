/*
 * PCM 格式转换（voice 组件内部模块）
 */
#include "pcm_convert.h"

void pcm16_to_u8_volume(const int16_t *in, size_t count, uint8_t vol_percent, uint8_t *out)
{
    if (in == NULL || out == NULL || count == 0) {
        return;
    }
    if (vol_percent > 100) {
        vol_percent = 100;
    }

    /* 音量映射为 0~256 的定点增益（100% = 256，即不衰减） */
    const int32_t gain = (int32_t)((uint32_t)vol_percent * 256U / 100U);

    for (size_t i = 0; i < count; i++) {
        int32_t s = (int32_t)in[i];
        s = (s * gain) >> 8;              /* 幅度缩放，保持 16bit 量级 */
        out[i] = (uint8_t)((s >> 8) + 128); /* 取高 8 位 + 中点偏移 -> 0~255 */
    }
}