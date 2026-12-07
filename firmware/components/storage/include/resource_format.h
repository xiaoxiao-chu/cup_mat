/*
 * 资源文件格式（storage 组件内部模块，纯逻辑，可主机端单元测试）
 *
 * 依据《资源格式与槽位表 v0.1（评审稿）》：
 *   - 每个资源文件 = 128 字节文件头 + 载荷，多字节整数全部小端；
 *   - 槽位编号与路径固定，不支持动态新增；
 *   - 载荷 CRC32 采用 IEEE 802.3（多项式 0xEDB88320，初值/结果异或 0xFFFFFFFF）。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RES_HEADER_SIZE    128
#define RES_MAGIC          "CUP1"
#define RES_HEADER_VERSION 1u

/* file_type 枚举（契约第 4 节） */
#define RES_TYPE_RGB565   1
#define RES_TYPE_RGB888   2
#define RES_TYPE_RGBA8888 3
#define RES_TYPE_WAV      4
#define RES_TYPE_FONT     5
#define RES_TYPE_SETTINGS 6

/* 设置文件槽位号 */
#define RES_SLOT_SETTINGS 62

/* 槽位总数：图片 4 + 语音 10 + 天气 40 + 字库 1 + 设置 1 = 56（62 是最大编号，中间有空号） */
#define RES_SLOT_COUNT 56

/* WAV 规范参数（契约第 7 节） */
#define RES_WAV_SAMPLE_RATE  22050u
#define RES_WAV_CHANNELS     1u
#define RES_WAV_BITS         16u

typedef struct {
    uint16_t slot_id;
    uint8_t  file_type;
    uint16_t width;        /* 图片宽（非图片为 0） */
    uint16_t height;       /* 图片高（非图片为 0） */
    uint32_t max_file_len; /* 文件总长上限（含 128 字节头） */
} resource_slot_t;

typedef struct {
    uint16_t header_version;
    uint16_t file_type;
    uint16_t slot_id;
    uint16_t width;
    uint16_t height;
    uint8_t  channels;
    uint8_t  sample_bits;
    uint32_t sample_rate;
    uint32_t payload_len;
    uint32_t crc32;
} res_header_t;

/**
 * @brief 槽位元数据查询。
 * @param slot_id  槽位编号
 * @param meta     输出元数据
 * @param path     输出相对路径（不含盘符，如 "voice/01_boot.wav"）
 * @param path_cap path 缓冲容量（≥24 字节足够）
 * @return true 槽位合法
 */
bool resource_slot_resolve(uint16_t slot_id, resource_slot_t *meta, char *path, size_t path_cap);

/** @brief 解析 128 字节文件头并校验魔数/版本/槽位号（与期望一致）。 */
esp_err_t resource_header_parse(const uint8_t buf[RES_HEADER_SIZE], uint16_t expect_slot,
                                res_header_t *out);

/** @brief 按槽位规格校验文件头与总长（类型/尺寸/载荷长度必须严格一致）。 */
esp_err_t resource_payload_check(const res_header_t *hdr, const resource_slot_t *meta,
                                 uint32_t total_file_len);

/** @brief 组装 128 字节文件头（保留区填 0）。 */
void resource_header_build(uint8_t buf[RES_HEADER_SIZE], uint16_t slot_id, uint8_t file_type,
                           uint16_t width, uint16_t height,
                           uint8_t channels, uint8_t sample_bits, uint32_t sample_rate,
                           uint32_t payload_len, uint32_t crc32);

/** @brief CRC32 增量计算：crc 初值 RES_CRC32_INIT，对全部数据 update 后取 RES_CRC32_FINAL。 */
#define RES_CRC32_INIT 0xFFFFFFFFu
uint32_t res_crc32_update(uint32_t crc, const void *data, size_t len);
#define RES_CRC32_FINAL(c) ((uint32_t)(c) ^ 0xFFFFFFFFu)

#ifdef __cplusplus
}
#endif