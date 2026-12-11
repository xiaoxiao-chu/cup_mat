/*
 * 存储服务（服务层，9 个接口头文件之一）
 *
 * 职责（对应设计图 FatFs 部分）：外部 Flash（W25Q64 8MB）上的资源文件管理、
 * 设置读写、槽位表查询。实现见《嵌入式软件设计》第五章（存储与资源设计）。
 *
 * 层次约定：
 *   - 本服务对上层提供"槽位语义"，业务代码不直接拼文件路径；
 *   - 资源文件格式（128 字节头/CRC/槽位表）见《资源格式与槽位表 v0.1》；
 *   - 芯片未接时服务降级为不可用（返回错误），不阻塞系统启动。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 资源读取句柄（不透明类型，内部含 FatFs 文件对象） */
typedef struct storage_file_s storage_file_t;

/* 上传事务句柄（不透明类型；同一时刻只允许一个上传） */
typedef struct storage_upload_s storage_upload_t;

/* 设置集合（与 cfg/setting.txt 的 key=value 行对应；valid 标注该项是否由用户设置过） */
typedef struct {
    char     wifi_ssid[33];
    char     wifi_password[65];
    char     city[33];
    uint16_t interval_minutes; /* 提醒间隔（分钟，5~180，与 App 协议对齐） */
    uint8_t  volume;           /* 0~100 */
    uint8_t  brightness;       /* 0~100 */
    uint8_t  light_mode;       /* 0=off,1=solid,2=rainbow,3=breathing,4=sparkle */
    bool     night_enabled;
    bool     light_mode_valid;
    bool     night_valid;
    bool     wifi_valid;
    bool     city_valid;
    bool     interval_valid;
    bool     volume_valid;
    bool     brightness_valid;
} storage_settings_t;

/* ---------------- 生命周期与容量 ---------------- */

/** @brief 初始化存储服务：SPI/芯片探测 -> FatFs 挂载（失败自动格式化）-> 目录骨架 -> 清理残留上传。
 *  @note  任何一步失败都只降级（日志告警），返回 ESP_OK 不阻塞启动；用 storage_is_mounted() 查询可用性。 */
esp_err_t storage_init(void);

/** @brief 文件系统是否已挂载可用 */
bool storage_is_mounted(void);

/** @brief 卷剩余空间（字节） */
esp_err_t storage_get_free_bytes(uint64_t *out);

/* ---------------- 读取（服务层使用） ---------------- */

/** @brief 按槽位打开资源读取（校验 128 字节头与槽位规格后定位到载荷）。 */
esp_err_t storage_open_read(uint16_t slot_id, storage_file_t **out);

/** @brief 从载荷读取。返回实际读取字节数；读满载荷后再读返回 0。 */
esp_err_t storage_read(storage_file_t *f, void *buf, size_t len, size_t *out_len);

/** @brief 关闭读取句柄并释放。 */
esp_err_t storage_close(storage_file_t *f);
esp_err_t storage_seek(storage_file_t *f, uint32_t offset);

/* ---------------- 上传事务（蓝牙上传映射到此） ---------------- */

/** @brief 开始上传：校验槽位/总长/剩余空间后创建临时文件。
 *  @param slot_id    目标槽位
 *  @param total_len  文件总长（含 128 字节头）
 *  @return ESP_ERR_NO_MEM 表示空间不足（对应协议错误码 0x03） */
esp_err_t storage_upload_begin(uint16_t slot_id, uint32_t total_len, storage_upload_t **out);

/** @brief 写入一块：offset 必须连续；数据可落在文件头/载荷任意位置。 */
esp_err_t storage_upload_write(storage_upload_t *u, uint32_t offset, const void *data, size_t len);

/** @brief 校验已接收数据的全文件 CRC32（App 的 upload_verify；不落地，可重复调用）。 */
esp_err_t storage_upload_verify(storage_upload_t *u, uint32_t expected_crc32);

/** @brief 完成上传：核对总长、校验文件头/尺寸/CRC 后原子替换生效。失败自动丢弃临时文件。 */
esp_err_t storage_upload_finish(storage_upload_t *u);

/** @brief 取消上传：丢弃临时文件，旧资源不受影响。 */
esp_err_t storage_upload_abort(storage_upload_t *u);

/* ---------------- 槽位管理 ---------------- */

/** @brief 查询槽位文件是否存在及文件总长。 */
esp_err_t storage_slot_query(uint16_t slot_id, bool *exists, uint32_t *file_len);

/** @brief 扫描全部槽位，输出缺失槽位编号列表（cap 为缓冲容量，missing_cnt 为总缺失数）。 */
esp_err_t storage_check_all(uint16_t *missing_ids, size_t cap, size_t *missing_cnt);

/* ---------------- 设置文件 ---------------- */

/** @brief 读取设置（未设置项 valid=false；文件不存在返回 ESP_ERR_NOT_FOUND）。 */
esp_err_t storage_settings_read(storage_settings_t *out);

/** @brief 写入设置（内部按资源文件格式落盘，原子替换）。 */
esp_err_t storage_settings_write(const storage_settings_t *in);

/* Merge only valid fields while holding the configuration transaction lock. */
esp_err_t storage_settings_update(const storage_settings_t *patch);

/* ---------------- 兼容接口 ---------------- */

/** @brief 读取用户设置的倒计时秒数；未设置时返回编译期默认值。 */
esp_err_t storage_read_countdown_s(unsigned *out_s);

#ifdef __cplusplus
}
#endif