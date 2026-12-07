/*
 * WAV 文件解析（voice 组件内部模块）
 *
 * RIFF/WAVE 结构（全部小端）：
 *   偏移 0   "RIFF" + 文件长-8 + "WAVE"
 *   之后是若干 chunk：4 字节 ID + 4 字节长度 + 载荷（奇数长度按规范补 1 字节）
 *   fmt  chunk 给出编码格式/声道数/采样率/位深
 *   data chunk 即 PCM 数据区
 */
#include "wav_reader.h"

#include <stdbool.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

esp_err_t wav_parse(const uint8_t *buf, size_t len, wav_info_t *out)
{
    if (buf == NULL || out == NULL || len < 12) {
        return ESP_ERR_INVALID_ARG;
    }
    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    wav_info_t tmp = {0};
    bool have_fmt = false;
    bool have_data = false;

    size_t pos = 12;
    while (pos + 8 <= len) {
        const uint8_t *id = buf + pos;
        const uint32_t size = rd32(buf + pos + 4);
        pos += 8;

        if (size > len - pos) {
            return ESP_ERR_INVALID_SIZE; /* 块长度超出缓冲，拒绝 */
        }

        if (memcmp(id, "fmt ", 4) == 0) {
            if (size < 16) {
                return ESP_ERR_INVALID_SIZE;
            }
            tmp.format          = rd16(buf + pos);
            tmp.channels        = rd16(buf + pos + 2);
            tmp.sample_rate     = rd32(buf + pos + 4);
            tmp.bits_per_sample = rd16(buf + pos + 14);
            have_fmt = true;
        } else if (memcmp(id, "data", 4) == 0) {
            tmp.pcm       = buf + pos;
            tmp.pcm_bytes = size;
            have_data = true;
        }

        pos += size;
        if (size & 1U) {
            pos++; /* RIFF 规范：奇数长度块后补 1 字节对齐 */
        }
    }

    if (!have_fmt || !have_data) {
        return ESP_ERR_NOT_FOUND;
    }

    *out = tmp;
    return ESP_OK;
}
esp_err_t wav_parse_stream(const uint8_t *buf, size_t len, wav_stream_info_t *out)
{
    if (buf == NULL || out == NULL || len < 12) {
        return ESP_ERR_INVALID_ARG;
    }
    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    wav_stream_info_t tmp = { 0 };
    bool have_fmt = false;
    bool have_data = false;

    size_t pos = 12;
    while (pos + 8 <= len) {
        const uint8_t *id = buf + pos;
        const uint32_t size = rd32(buf + pos + 4);
        pos += 8;

        if (memcmp(id, "fmt ", 4) == 0) {
            if (size < 16 || pos + 16 > len) {
                return ESP_ERR_INVALID_SIZE; /* fmt 头必须完整在缓冲内 */
            }
            tmp.format          = rd16(buf + pos);
            tmp.channels        = rd16(buf + pos + 2);
            tmp.sample_rate     = rd32(buf + pos + 4);
            tmp.bits_per_sample = rd16(buf + pos + 14);
            have_fmt = true;
        } else if (memcmp(id, "data", 4) == 0) {
            tmp.data_offset = (uint32_t)pos;
            tmp.data_len = size;
            have_data = true;
        }

        /* 只跳过 chunk 头；data 内容不要求在缓冲内。
         * 注意：若接下来是 data 内容，循环条件自然结束（pos 超 len）。 */
        if (pos + size < pos) {
            return ESP_ERR_INVALID_SIZE; /* 溢出保护 */
        }
        if (memcmp(id, "data", 4) == 0) {
            break; /* data 之后的内容不再解析 */
        }
        pos += size;
        if (size & 1U) {
            pos++;
        }
    }

    if (!have_fmt || !have_data) {
        return ESP_ERR_NOT_FOUND;
    }
    *out = tmp;
    return ESP_OK;
}
