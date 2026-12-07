/*
 * 资源文件格式（storage 组件内部模块）
 *
 * 槽位表以"规则"形式表达：图片 4 个、语音 10 个、天气 40 个、字库 1 个、设置 1 个，
 * 编号与路径以《资源格式与槽位表 v0.1（评审稿）》第 5 节为准。
 */
#include "resource_format.h"

#include <stdio.h>
#include <string.h>

/* ---- 静态元数据表（只读） ---- */

/* 图片槽位 1~4 */
static const char *const s_img_paths[4] = {
    "img/main_bg.bin", "img/face_idle.bin", "img/face_count.bin", "img/face_timeout.bin",
};
static const uint8_t s_img_types[4] = {
    RES_TYPE_RGB565, RES_TYPE_RGB888, RES_TYPE_RGB888, RES_TYPE_RGB888,
};
static const uint16_t s_img_w[4] = { 428, 160, 160, 160 };
static const uint16_t s_img_h[4] = { 142, 140, 140, 140 };
static const uint32_t s_img_max[4] = { 121680, 67328, 67328, 67328 };

/* 语音槽位 11~20（V1~V10） */
static const char *const s_voice_paths[10] = {
    "voice/01_boot.wav",       "voice/02_cup_placed.wav", "voice/03_timeout.wav",
    "voice/04_cup_removed.wav", "voice/05_weather_sunny.wav", "voice/06_weather_rain.wav",
    "voice/07_water_tip.wav",  "voice/08_morning.wav",   "voice/09_noon.wav",
    "voice/10_evening.wav",
};
static const uint32_t s_voice_max[10] = {
    352972, 352972, 220672, 220672, 352972, 441172, 441172, 529372, 529372, 529372,
};

bool resource_slot_resolve(uint16_t slot_id, resource_slot_t *meta, char *path, size_t path_cap)
{
    if (meta == NULL || path == NULL || path_cap == 0) {
        return false;
    }
    memset(meta, 0, sizeof(*meta));
    meta->slot_id = slot_id;

    if (slot_id >= 1 && slot_id <= 4) {
        const size_t i = slot_id - 1;
        meta->file_type = s_img_types[i];
        meta->width = s_img_w[i];
        meta->height = s_img_h[i];
        meta->max_file_len = s_img_max[i];
        snprintf(path, path_cap, "%s", s_img_paths[i]);
        return true;
    }
    if (slot_id >= 11 && slot_id <= 20) {
        const size_t i = slot_id - 11;
        meta->file_type = RES_TYPE_WAV;
        meta->max_file_len = s_voice_max[i];
        snprintf(path, path_cap, "%s", s_voice_paths[i]);
        return true;
    }
    if (slot_id >= 21 && slot_id <= 60) { /* W0~W39 */
        meta->file_type = RES_TYPE_RGBA8888;
        meta->width = 32;
        meta->height = 32;
        meta->max_file_len = 4224;
        snprintf(path, path_cap, "weather/%02u.bin", (unsigned)(slot_id - 21));
        return true;
    }
    if (slot_id == 61) { /* F1 字库 */
        meta->file_type = RES_TYPE_FONT;
        meta->max_file_len = 2u * 1024u * 1024u;
        snprintf(path, path_cap, "font/font.bin");
        return true;
    }
    if (slot_id == RES_SLOT_SETTINGS) { /* S1 设置 */
        meta->file_type = RES_TYPE_SETTINGS;
        meta->max_file_len = 4096;
        snprintf(path, path_cap, "cfg/setting.txt");
        return true;
    }
    return false;
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

esp_err_t resource_header_parse(const uint8_t buf[RES_HEADER_SIZE], uint16_t expect_slot,
                                res_header_t *out)
{
    if (buf == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (memcmp(buf, RES_MAGIC, 4) != 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    res_header_t h;
    h.header_version = rd16(buf + 0x04);
    h.file_type      = rd16(buf + 0x06);
    h.slot_id        = rd16(buf + 0x08);
    h.width          = rd16(buf + 0x0A);
    h.height         = rd16(buf + 0x0C);
    h.channels       = buf[0x0E];
    h.sample_bits    = buf[0x0F];
    h.sample_rate    = rd32(buf + 0x10);
    h.payload_len    = rd32(buf + 0x14);
    h.crc32          = rd32(buf + 0x18);

    if (h.header_version != RES_HEADER_VERSION || h.slot_id != expect_slot) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *out = h;
    return ESP_OK;
}

esp_err_t resource_payload_check(const res_header_t *hdr, const resource_slot_t *meta,
                                 uint32_t total_file_len)
{
    if (hdr == NULL || meta == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (hdr->file_type != meta->file_type) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (total_file_len > meta->max_file_len) {
        return ESP_ERR_INVALID_SIZE;
    }
    if ((uint64_t)hdr->payload_len + RES_HEADER_SIZE != total_file_len) {
        return ESP_ERR_INVALID_SIZE;
    }

    switch (meta->file_type) {
    case RES_TYPE_RGB565:
        if (hdr->width != meta->width || hdr->height != meta->height ||
            hdr->payload_len != (uint32_t)meta->width * meta->height * 2u) {
            return ESP_ERR_INVALID_SIZE;
        }
        break;
    case RES_TYPE_RGB888:
        if (hdr->width != meta->width || hdr->height != meta->height ||
            hdr->payload_len != (uint32_t)meta->width * meta->height * 3u) {
            return ESP_ERR_INVALID_SIZE;
        }
        break;
    case RES_TYPE_RGBA8888:
        if (hdr->width != meta->width || hdr->height != meta->height ||
            hdr->payload_len != (uint32_t)meta->width * meta->height * 4u) {
            return ESP_ERR_INVALID_SIZE;
        }
        break;
    case RES_TYPE_WAV:
        if (hdr->channels != RES_WAV_CHANNELS || hdr->sample_bits != RES_WAV_BITS ||
            hdr->sample_rate != RES_WAV_SAMPLE_RATE) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        if (hdr->payload_len < 44) { /* 至少含 RIFF 头 */
            return ESP_ERR_INVALID_SIZE;
        }
        break;
    default:
        /* 字库/设置：只约束总长（上方已检查） */
        break;
    }
    return ESP_OK;
}

void resource_header_build(uint8_t buf[RES_HEADER_SIZE], uint16_t slot_id, uint8_t file_type,
                           uint16_t width, uint16_t height,
                           uint8_t channels, uint8_t sample_bits, uint32_t sample_rate,
                           uint32_t payload_len, uint32_t crc32)
{
    memset(buf, 0, RES_HEADER_SIZE);
    memcpy(buf, RES_MAGIC, 4);
    wr16(buf + 0x04, (uint16_t)RES_HEADER_VERSION);
    wr16(buf + 0x06, file_type);
    wr16(buf + 0x08, slot_id);
    wr16(buf + 0x0A, width);
    wr16(buf + 0x0C, height);
    buf[0x0E] = channels;
    buf[0x0F] = sample_bits;
    wr32(buf + 0x10, sample_rate);
    wr32(buf + 0x14, payload_len);
    wr32(buf + 0x18, crc32);
    /* 0x1C~0x7F 保留为 0 */
}

/* ---- CRC32（IEEE 802.3，查表法，表首次使用时生成） ---- */

static uint32_t s_crc_table[256];
static bool s_crc_ready;

uint32_t res_crc32_update(uint32_t crc, const void *data, size_t len)
{
    if (!s_crc_ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            s_crc_table[i] = c;
        }
        s_crc_ready = true;
    }

    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) {
        crc = s_crc_table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}