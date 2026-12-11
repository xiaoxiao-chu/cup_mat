/*
 * 存储服务实现 v1.0（对应《嵌入式软件设计》第五章）
 *
 * 结构：
 *   - 平台层抽象：storage_platform_init() / storage_platform_diskio()
 *       由 diskio_w25q64.c（固件）或 ram_diskio.c（主机测试）实现；
 *   - 使用 FatFs 原生 API（f_xxx），经 ff_diskio_register 注册块设备；
 *   - 上传事务：临时文件 -> 校验（头/长度/CRC32）-> 原子重命名；
 *   - 设置文件：key=value 文本，按资源文件格式（128 字节头）落盘。
 */
#include "storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "diskio_impl.h"
#include "ff.h"
#include "resource_format.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#ifdef ESP_PLATFORM
#include "nvs.h"
#include "nvs_flash.h"
#endif

static const char *TAG = "storage";

/* 平台层（由各平台实现） */
extern esp_err_t storage_platform_init(void);
extern const ff_diskio_impl_t *storage_platform_diskio(void);

#define STORAGE_SECTOR_SIZE     4096u
#define STORAGE_MKFS_WORK_SIZE  4096u

struct storage_file_s {
    FIL      fil;
    uint32_t payload_len;
    uint32_t remain;   /* 载荷剩余字节 */
    uint16_t slot_id;
};

struct storage_upload_s {
    FIL      fil;
    bool     busy;
    bool     fil_open;
    uint16_t slot_id;
    uint32_t total_len;
    uint32_t written;
    uint32_t crc;       /* 载荷 CRC（资源头内的 crc32 字段） */
    uint32_t full_crc;  /* 全文件 CRC（含 128 字节头，供 App 的 upload_verify 校验） */
    uint8_t  header[RES_HEADER_SIZE];
};

static FATFS    s_fs;
static bool     s_mounted;
static BYTE     s_pdrv;
static uint8_t  s_mkfs_work[STORAGE_MKFS_WORK_SIZE];
static storage_upload_t s_upload;   /* 单上传事务（BLE 指令串行） */
/* 服务层共享状态保护：设置读取使用内部静态缓冲，多任务并发时必须串行。
 * （文件系统调用本身由 FatFs 的卷级互斥保证线程安全） */
static SemaphoreHandle_t s_settings_lock;

/* 组装 "盘符:/相对路径"，如 0:/voice/01_boot.wav */
static void make_path(char *buf, size_t cap, const char *rel)
{
    snprintf(buf, cap, "%u:/%s", (unsigned)s_pdrv, rel);
}

static esp_err_t mount_volume(void)
{
    FRESULT fr = f_mount(&s_fs, "0:", 1);
    if (fr == FR_OK) {
        s_mounted = true;
        return ESP_OK;
    }

    if (fr != FR_NO_FILESYSTEM) {
        ESP_LOGE(TAG, "挂载失败 %d，保留现有介质，不自动擦除", (int)fr);
        return ESP_FAIL;
    }
    /* 仅空片/未格式化介质创建文件系统；I/O 错误不触发格式化。 */
    ESP_LOGW(TAG, "文件系统挂载失败（FRESULT=%d），尝试格式化重建", (int)fr);
    /* FM_SFD：整片 Flash 作为一个卷（无 MBR 分区表），与 f_mount 的挂载方式一致。
     * n_root=128：FAT12/16 的根目录项数必须是"每扇区项数"（4096/32=128）的整数倍，
     * 否则（auto 会给 224）挂载会被 FatFs 拒绝（2026-12-07 主机测试发现）。 */
    const MKFS_PARM opt = { .fmt = FM_SFD | FM_ANY, .n_root = 128 };
    fr = f_mkfs("0:", &opt, s_mkfs_work, sizeof(s_mkfs_work));
    if (fr != FR_OK) {
        ESP_LOGE(TAG, "格式化失败（FRESULT=%d）", (int)fr);
        return ESP_FAIL;
    }
    ESP_LOGW(TAG, "格式化完成：资源全部缺失，需经 App 重新上传");

    fr = f_mount(&s_fs, "0:", 1);
    if (fr != FR_OK) {
        ESP_LOGE(TAG, "重新挂载失败（FRESULT=%d）", (int)fr);
        return ESP_FAIL;
    }
    s_mounted = true;
    return ESP_OK;
}

static esp_err_t ensure_dirs(void)
{
    static const char *const dirs[] = { "img", "voice", "weather", "font", "cfg", "upload" };

    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        char path[32];
        make_path(path, sizeof(path), dirs[i]);

        FILINFO fi;
        if (f_stat(path, &fi) == FR_OK && (fi.fattrib & AM_DIR)) {
            continue;
        }
        FRESULT fr = f_mkdir(path);
        if (fr != FR_OK && fr != FR_EXIST) {
            ESP_LOGE(TAG, "创建目录 %s 失败（FRESULT=%d）", dirs[i], (int)fr);
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

/* FAT rename does not overwrite. Keep the previous file until installation succeeds.
 * A per-slot backup also makes the rename window recoverable on the next boot. */
static esp_err_t replace_file(const char *tmp, const char *target, uint16_t slot_id)
{
    char backup[40];
    snprintf(backup, sizeof(backup), "%u:/upload/slot_%u.bak", (unsigned)s_pdrv, (unsigned)slot_id);
    FILINFO fi;
    if (f_stat(backup, &fi) == FR_OK) {
        if (f_stat(target, &fi) != FR_OK) {
            if (f_rename(backup, target) != FR_OK) return ESP_FAIL;
        } else if (f_unlink(backup) != FR_OK) return ESP_FAIL;
    }
    bool had_old = f_stat(target, &fi) == FR_OK;
    if (had_old && f_rename(target, backup) != FR_OK) return ESP_FAIL;
    if (f_rename(tmp, target) != FR_OK) {
        if (had_old && f_rename(backup, target) != FR_OK)
            ESP_LOGE(TAG, "旧资源保留在备份，重启后恢复：%u", (unsigned)slot_id);
        return ESP_FAIL;
    }
    if (had_old) f_unlink(backup);
    return ESP_OK;
}

static void recover_replacements(void)
{
    for (uint16_t id = 1; id <= RES_SLOT_SETTINGS; ++id) {
        resource_slot_t meta;
        char rel[32], target[40], backup[40];
        if (!resource_slot_resolve(id, &meta, rel, sizeof(rel))) continue;
        make_path(target, sizeof(target), rel);
        snprintf(backup, sizeof(backup), "%u:/upload/slot_%u.bak", (unsigned)s_pdrv, (unsigned)id);
        FILINFO fi;
        if (f_stat(backup, &fi) != FR_OK) continue;
        if (f_stat(target, &fi) == FR_OK) f_unlink(backup);
        else if (f_rename(backup, target) != FR_OK)
            ESP_LOGE(TAG, "恢复槽位 %u 失败，保留备份", (unsigned)id);
    }
}

static void cleanup_upload_tmp(void)
{
    char path[32];
    make_path(path, sizeof(path), "upload/tmp.bin");
    FILINFO fi;
    if (f_stat(path, &fi) == FR_OK) {
        f_unlink(path);
        ESP_LOGW(TAG, "清理残留的上传临时文件");
    }
}

esp_err_t storage_init(void)
{
    if (s_mounted) {
        if (!s_upload.busy) recover_replacements();
        return ESP_OK; /* 幂等，并恢复可识别的替换残留 */
    }

    if (s_settings_lock == NULL) {
        s_settings_lock = xSemaphoreCreateRecursiveMutex();
        if (s_settings_lock == NULL) return ESP_ERR_NO_MEM;
    }
#ifdef ESP_PLATFORM
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err != ESP_OK) return nvs_err; /* 不静默擦除已保存配置 */
#endif
    esp_err_t err = storage_platform_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "外部 Flash 不可用（%s），存储服务降级（语音/图片功能不可用）",
                 esp_err_to_name(err));
        return ESP_OK; /* 不阻塞系统启动 */
    }

    if (ff_diskio_get_drive(&s_pdrv) != ESP_OK) {
        ESP_LOGE(TAG, "无可用盘符，存储服务不可用");
        return ESP_OK;
    }
    ff_diskio_register(s_pdrv, storage_platform_diskio());

    if (mount_volume() != ESP_OK) {
        ESP_LOGE(TAG, "存储服务不可用（挂载与格式化均失败）");
        ff_diskio_unregister(s_pdrv);
        return ESP_OK;
    }

    ensure_dirs();          /* 失败仅记录，不清空挂载状态 */
    recover_replacements();
    cleanup_upload_tmp();

    if (s_settings_lock == NULL) {
        s_settings_lock = xSemaphoreCreateRecursiveMutex();
    }

    size_t missing = 0;
    storage_check_all(NULL, 0, &missing);

    uint64_t free_bytes = 0;
    storage_get_free_bytes(&free_bytes);
    ESP_LOGI(TAG, "存储服务就绪：W25Q64 8MB FatFs，剩余 %u KB，槽位 %u 个，缺失 %u 个",
             (unsigned)(free_bytes / 1024), (unsigned)RES_SLOT_COUNT, (unsigned)missing);

    return ESP_OK;
}

bool storage_is_mounted(void)
{
    return s_mounted;
}

esp_err_t storage_get_free_bytes(uint64_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_mounted) {
        return ESP_ERR_INVALID_STATE;
    }

    DWORD fre_clust = 0;
    FATFS *fs = NULL;
    if (f_getfree("0:", &fre_clust, &fs) != FR_OK || fs == NULL) {
        return ESP_FAIL;
    }
    *out = (uint64_t)fre_clust * fs->csize * STORAGE_SECTOR_SIZE;
    return ESP_OK;
}

/* ---------------- 读取 ---------------- */

esp_err_t storage_open_read(uint16_t slot_id, storage_file_t **out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_mounted) {
        return ESP_ERR_INVALID_STATE;
    }

    resource_slot_t meta;
    char rel[32];
    if (!resource_slot_resolve(slot_id, &meta, rel, sizeof(rel))) {
        return ESP_ERR_INVALID_ARG;
    }

    storage_file_t *f = (storage_file_t *)calloc(1, sizeof(storage_file_t));
    if (f == NULL) {
        return ESP_ERR_NO_MEM;
    }

    char path[40];
    make_path(path, sizeof(path), rel);
    FRESULT fr = f_open(&f->fil, path, FA_READ);
    if (fr != FR_OK) {
        free(f);
        return (fr == FR_NO_FILE) ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }

    esp_err_t err = ESP_OK;
    res_header_t h;
    do {
        const uint32_t total = (uint32_t)f_size(&f->fil);
        if (total < RES_HEADER_SIZE || total > meta.max_file_len) {
            err = ESP_ERR_INVALID_SIZE;
            break;
        }
        uint8_t hdr[RES_HEADER_SIZE];
        UINT br = 0;
        if (f_read(&f->fil, hdr, RES_HEADER_SIZE, &br) != FR_OK || br != RES_HEADER_SIZE) {
            err = ESP_FAIL;
            break;
        }
        err = resource_header_parse(hdr, slot_id, &h);
        if (err != ESP_OK) {
            break;
        }
        err = resource_payload_check(&h, &meta, total);
        if (err != ESP_OK) {
            break;
        }
        f->payload_len = h.payload_len;
        f->remain = h.payload_len;
        f->slot_id = slot_id;
        *out = f;
        return ESP_OK;
    } while (0);

    f_close(&f->fil);
    free(f);
    return err;
}

esp_err_t storage_read(storage_file_t *f, void *buf, size_t len, size_t *out_len)
{
    if (f == NULL || buf == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (len > f->remain) {
        len = f->remain;
    }
    if (len == 0) {
        return ESP_OK;
    }

    UINT br = 0;
    if (f_read(&f->fil, buf, (UINT)len, &br) != FR_OK) {
        return ESP_FAIL;
    }
    f->remain -= br;
    if (out_len != NULL) {
        *out_len = br;
    }
    return ESP_OK;
}

esp_err_t storage_seek(storage_file_t *f, uint32_t offset)
{
    if (!f || offset > f->payload_len) return ESP_ERR_INVALID_ARG;
    if (f_lseek(&f->fil, RES_HEADER_SIZE + offset) != FR_OK) return ESP_FAIL;
    f->remain = f->payload_len - offset;
    return ESP_OK;
}

esp_err_t storage_close(storage_file_t *f)
{
    if (f == NULL) {
        return ESP_OK;
    }
    f_close(&f->fil);
    free(f);
    return ESP_OK;
}

/* ---------------- 上传事务 ---------------- */

esp_err_t storage_upload_begin(uint16_t slot_id, uint32_t total_len, storage_upload_t **out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_mounted) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_upload.busy) {
        return ESP_ERR_INVALID_STATE;
    }

    resource_slot_t meta;
    char rel[32];
    if (!resource_slot_resolve(slot_id, &meta, rel, sizeof(rel))) {
        return ESP_ERR_INVALID_ARG;
    }
    if (total_len < RES_HEADER_SIZE || total_len > meta.max_file_len) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 空间检查：总长 + 4KB 余量（对应协议错误码 0x03） */
    uint64_t free_bytes = 0;
    if (storage_get_free_bytes(&free_bytes) == ESP_OK &&
        free_bytes < (uint64_t)total_len + 4096u) {
        return ESP_ERR_NO_MEM;
    }

    memset(&s_upload, 0, sizeof(s_upload));
    char tmp[32];
    make_path(tmp, sizeof(tmp), "upload/tmp.bin");
    FRESULT fr = f_open(&s_upload.fil, tmp, FA_CREATE_ALWAYS | FA_WRITE);
    if (fr != FR_OK) {
        ESP_LOGE(TAG, "创建上传临时文件失败（FRESULT=%d）", (int)fr);
        return ESP_FAIL;
    }

    s_upload.fil_open = true;
    s_upload.busy = true;
    s_upload.slot_id = slot_id;
    s_upload.total_len = total_len;
    s_upload.written = 0;
    s_upload.crc = RES_CRC32_INIT;
    s_upload.full_crc = RES_CRC32_INIT;

    *out = &s_upload;
    return ESP_OK;
}

esp_err_t storage_upload_write(storage_upload_t *u, uint32_t offset, const void *data, size_t len)
{
    if (u == NULL || !u->busy || !u->fil_open) {
        return ESP_ERR_INVALID_STATE;
    }
    if (data == NULL && len > 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (offset != u->written) {
        return ESP_ERR_INVALID_ARG; /* 偏移必须连续 */
    }
    if ((uint64_t)u->written + len > u->total_len) {
        return ESP_ERR_INVALID_SIZE;
    }

    /* 文件头部分（前 128 字节）进内存缓冲，不进 CRC；其余增量计算 CRC */
    const uint8_t *p = (const uint8_t *)data;
    size_t remain = len;
    if (offset < RES_HEADER_SIZE) {
        size_t n = RES_HEADER_SIZE - offset;
        if (n > remain) {
            n = remain;
        }
        memcpy(u->header + offset, p, n);
        p += n;
        remain -= n;
    }
    uint32_t crc = u->crc;
    if (remain > 0) {
        crc = res_crc32_update(crc, p, remain);
    }

    UINT bw = 0;
    if (f_write(&u->fil, data, (UINT)len, &bw) != FR_OK || bw != len) {
        ESP_LOGE(TAG, "上传写入失败（%u/%u 字节）", (unsigned)bw, (unsigned)len);
        return ESP_FAIL; /* busy 保持，由调用方 abort */
    }

    u->crc = crc;
    u->full_crc = res_crc32_update(u->full_crc, data, len);
    u->written += (uint32_t)len;
    return ESP_OK;
}

esp_err_t storage_upload_verify(storage_upload_t *u, uint32_t expected_crc32)
{
    if (u == NULL || !u->busy) {
        return ESP_ERR_INVALID_STATE;
    }
    if (u->written != u->total_len) return ESP_ERR_INVALID_SIZE;
    const uint32_t crc = RES_CRC32_FINAL(u->full_crc);
    return (crc == expected_crc32) ? ESP_OK : ESP_ERR_INVALID_CRC;
}

static uint32_t wav_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static bool validate_wav_upload(uint32_t payload_len) {
    char path[40]; make_path(path, sizeof(path), "upload/tmp.bin");
    FIL f; UINT got = 0; uint8_t wav[44];
    if (f_open(&f, path, FA_READ) != FR_OK) return false;
    bool ok = f_lseek(&f, RES_HEADER_SIZE) == FR_OK && f_read(&f, wav, sizeof(wav), &got) == FR_OK && got == sizeof(wav);
    f_close(&f);
    return ok && memcmp(wav, "RIFF", 4) == 0 && memcmp(wav + 8, "WAVEfmt ", 8) == 0 &&
        memcmp(wav + 36, "data", 4) == 0 && wav_u32(wav + 4) == payload_len - 8 &&
        wav_u32(wav + 16) == 16 && wav[20] == 1 && !wav[21] && wav[22] == 1 && !wav[23] &&
        wav_u32(wav + 24) == 22050 && wav_u32(wav + 28) == 44100 && wav[32] == 2 && !wav[33] &&
        wav[34] == 16 && !wav[35] && wav_u32(wav + 40) == payload_len - 44 && (payload_len - 44) % 2 == 0;
}

/* 丢弃临时文件并复位事务状态 */
static void upload_discard(storage_upload_t *u)
{
    if (u->fil_open) {
        f_close(&u->fil);
        u->fil_open = false;
    }
    char tmp[32];
    make_path(tmp, sizeof(tmp), "upload/tmp.bin");
    f_unlink(tmp);
    u->busy = false;
}

esp_err_t storage_upload_finish(storage_upload_t *u)
{
    if (u == NULL || !u->busy) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t result = ESP_FAIL;
    do {
        if (u->written != u->total_len) {
            ESP_LOGW(TAG, "上传未完成：%u/%u 字节", (unsigned)u->written, (unsigned)u->total_len);
            result = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (u->fil_open) {
            if (f_close(&u->fil) != FR_OK) {
                ESP_LOGE(TAG, "关闭临时文件失败");
                break;
            }
            u->fil_open = false;
        }

        /* 文件头校验 */
        res_header_t h;
        if (resource_header_parse(u->header, u->slot_id, &h) != ESP_OK) {
            ESP_LOGW(TAG, "上传文件头非法（槽位 %u）", (unsigned)u->slot_id);
            result = ESP_ERR_INVALID_RESPONSE;
            break;
        }
        resource_slot_t meta;
        char rel[32];
        resource_slot_resolve(u->slot_id, &meta, rel, sizeof(rel));
        if (resource_payload_check(&h, &meta, u->total_len) != ESP_OK) {
            ESP_LOGW(TAG, "上传内容与槽位规格不符（槽位 %u）", (unsigned)u->slot_id);
            result = ESP_ERR_INVALID_SIZE;
            break;
        }

        if (h.file_type == RES_TYPE_WAV && !validate_wav_upload(h.payload_len)) {
            result = ESP_ERR_INVALID_RESPONSE; break;
        }

        /* 载荷 CRC 校验 */
        const uint32_t crc = RES_CRC32_FINAL(u->crc);
        if (crc != h.crc32) {
            ESP_LOGW(TAG, "上传 CRC 校验失败（计算 0x%08X，文件 0x%08X）",
                     (unsigned)crc, (unsigned)h.crc32);
            result = ESP_ERR_INVALID_CRC;
            break;
        }

        char tmp[32], target[40];
        make_path(tmp, sizeof(tmp), "upload/tmp.bin");
        make_path(target, sizeof(target), rel);
        if (replace_file(tmp, target, u->slot_id) != ESP_OK) break;
        result = ESP_OK;
    } while (0);

    if (result != ESP_OK) {
        upload_discard(u);
    } else {
        u->busy = false;
    }
    return result;
}

esp_err_t storage_upload_abort(storage_upload_t *u)
{
    if (u == NULL || !u->busy) {
        return ESP_ERR_INVALID_STATE;
    }
    upload_discard(u);
    return ESP_OK;
}

/* ---------------- 槽位管理 ---------------- */

esp_err_t storage_slot_query(uint16_t slot_id, bool *exists, uint32_t *file_len)
{
    if (exists == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *exists = false;
    if (file_len != NULL) {
        *file_len = 0;
    }

    resource_slot_t meta;
    char rel[32];
    if (!resource_slot_resolve(slot_id, &meta, rel, sizeof(rel))) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_mounted) {
        return ESP_ERR_INVALID_STATE;
    }

    char path[40];
    make_path(path, sizeof(path), rel);
    FILINFO fi;
    if (f_stat(path, &fi) != FR_OK) {
        return ESP_OK;
    }
    *exists = true;
    if (file_len != NULL) {
        *file_len = (uint32_t)fi.fsize;
    }
    return ESP_OK;
}

esp_err_t storage_check_all(uint16_t *missing_ids, size_t cap, size_t *missing_cnt)
{
    size_t n = 0;
    for (uint16_t id = 1; id <= RES_SLOT_SETTINGS; id++) {
        resource_slot_t meta;
        char rel[32];
        if (!resource_slot_resolve(id, &meta, rel, sizeof(rel))) {
            continue;
        }
        bool exists = false;
        if (storage_slot_query(id, &exists, NULL) != ESP_OK) {
            exists = false;
        }
        if (!exists) {
            if (missing_ids != NULL && n < cap) {
                missing_ids[n] = id;
            }
            n++;
        }
    }
    if (missing_cnt != NULL) {
        *missing_cnt = n;
    }
    return ESP_OK;
}

/* ---------------- 设置文件 ---------------- */

static void settings_set_str(char *dst, size_t cap, const char *val, bool *valid)
{
    strncpy(dst, val, cap - 1);
    dst[cap - 1] = '\0';
    *valid = true;
}

static void settings_parse(const char *text, storage_settings_t *out)
{
    const char *p = text;
    char line[96];

    while (*p != '\0') {
        const char *eol = strpbrk(p, "\r\n");
        size_t len = eol ? (size_t)(eol - p) : strlen(p);

        if (len > 0 && len < sizeof(line)) {
            memcpy(line, p, len);
            line[len] = '\0';
            char *eq = strchr(line, '=');
            if (eq != NULL) {
                *eq = '\0';
                const char *key = line;
                const char *val = eq + 1;
                long num = strtol(val, NULL, 10);

                if (strcmp(key, "wifi_ssid") == 0) {
                    settings_set_str(out->wifi_ssid, sizeof(out->wifi_ssid), val, &out->wifi_valid);
                } else if (strcmp(key, "wifi_password") == 0) {
                    settings_set_str(out->wifi_password, sizeof(out->wifi_password), val, &out->wifi_valid);
                } else if (strcmp(key, "city") == 0) {
                    settings_set_str(out->city, sizeof(out->city), val, &out->city_valid);
                } else if (strcmp(key, "interval_minutes") == 0) {
                    out->interval_minutes = (uint16_t)(num < 5 ? 5 : (num > 180 ? 180 : num));
                    out->interval_valid = true;
                } else if (strcmp(key, "volume") == 0) {
                    out->volume = (uint8_t)(num < 0 ? 0 : (num > 100 ? 100 : num));
                    out->volume_valid = true;
                } else if (strcmp(key, "light_mode") == 0) {
                    out->light_mode = (uint8_t)(num < 0 ? 0 : (num > 4 ? 4 : num));
                    out->light_mode_valid = true;
                } else if (strcmp(key, "night_enabled") == 0) {
                    out->night_enabled = num != 0;
                    out->night_valid = true;
                } else if (strcmp(key, "brightness") == 0) {
                    out->brightness = (uint8_t)(num < 0 ? 0 : (num > 100 ? 100 : num));
                    out->brightness_valid = true;
                }
            }
        }

        if (eol == NULL) {
            break;
        }
        p = eol + 1;
        while (*p == '\r' || *p == '\n') {
            p++;
        }
    }
}

static esp_err_t settings_read_unlocked(storage_settings_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
#ifdef ESP_PLATFORM
    nvs_handle_t handle;
    esp_err_t ne = nvs_open("cupmat_cfg", NVS_READONLY, &handle);
    if (ne == ESP_OK) {
        char text[1024];
        size_t size = sizeof(text);
        ne = nvs_get_str(handle, "settings", text, &size);
        nvs_close(handle);
        if (ne == ESP_OK) { settings_parse(text, out); return ESP_OK; }
    }
    if (ne != ESP_ERR_NVS_NOT_FOUND) return ne;
#endif
    if (!s_mounted) {
        return ESP_ERR_NOT_FOUND;
    }
    if (s_settings_lock != NULL) {
        xSemaphoreTakeRecursive(s_settings_lock, portMAX_DELAY); /* 共享静态缓冲，串行化 */
    }

    esp_err_t err = ESP_OK;
    storage_file_t *f = NULL;
    static char s_text[4096 + 1];

    do {
        err = storage_open_read(RES_SLOT_SETTINGS, &f);
        if (err != ESP_OK) {
            break;
        }
        size_t total = 0;
        do {
            size_t got = 0;
            err = storage_read(f, s_text + total, sizeof(s_text) - 1 - total, &got);
            if (err != ESP_OK) {
                break;
            }
            total += got;
            if (got == 0 || total >= sizeof(s_text) - 1) {
                break;
            }
        } while (true);
        storage_close(f);
        if (err != ESP_OK) {
            break;
        }
        s_text[total] = '\0';
        settings_parse(s_text, out);
    } while (0);

    if (s_settings_lock != NULL) {
        xSemaphoreGiveRecursive(s_settings_lock);
    }
    return err;
}

/* 按资源文件格式写入一个槽位文件（本地可信数据，仅用于设置等系统写入） */
#ifndef ESP_PLATFORM
static esp_err_t write_slot_file(uint16_t slot_id, const void *payload, size_t len)
{
    resource_slot_t meta;
    char rel[32];
    if (!resource_slot_resolve(slot_id, &meta, rel, sizeof(rel))) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len + RES_HEADER_SIZE > meta.max_file_len) {
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t header[RES_HEADER_SIZE];
    const uint32_t crc = RES_CRC32_FINAL(res_crc32_update(RES_CRC32_INIT, payload, len));
    resource_header_build(header, slot_id, meta.file_type, meta.width, meta.height, 0, 0, 0,
                          (uint32_t)len, crc);

    char tmp[32];
    char target[40];
    make_path(tmp, sizeof(tmp), "upload/settings.tmp");
    make_path(target, sizeof(target), rel);

    FIL fil;
    FRESULT fr = f_open(&fil, tmp, FA_CREATE_ALWAYS | FA_WRITE);
    if (fr != FR_OK) {
        return ESP_FAIL;
    }
    UINT bw = 0;
    if (f_write(&fil, header, RES_HEADER_SIZE, &bw) != FR_OK || bw != RES_HEADER_SIZE ||
        f_write(&fil, payload, (UINT)len, &bw) != FR_OK || bw != (UINT)len) {
        f_close(&fil);
        f_unlink(tmp);
        return ESP_FAIL;
    }
    if (f_close(&fil) != FR_OK) {
        f_unlink(tmp);
        return ESP_FAIL;
    }

    if (replace_file(tmp, target, slot_id) != ESP_OK) {
        f_unlink(tmp);
        return ESP_FAIL;
    }
    return ESP_OK;
}

#endif

static esp_err_t settings_write_unlocked(const storage_settings_t *in)
{
    if (in == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
#ifndef ESP_PLATFORM
    if (!s_mounted) return ESP_ERR_INVALID_STATE;
#endif

    if ((in->interval_valid && (in->interval_minutes < 5 || in->interval_minutes > 180 || in->interval_minutes % 5)) ||
        (in->volume_valid && in->volume > 100) || (in->brightness_valid && in->brightness > 100) ||
        (in->light_mode_valid && in->light_mode > 4) ||
        (in->wifi_valid && (strnlen(in->wifi_ssid, sizeof(in->wifi_ssid)) >= sizeof(in->wifi_ssid) ||
         strnlen(in->wifi_password, sizeof(in->wifi_password)) >= sizeof(in->wifi_password) ||
         strpbrk(in->wifi_ssid, "\r\n") || strpbrk(in->wifi_password, "\r\n"))) ||
        (in->city_valid && (strnlen(in->city, sizeof(in->city)) >= sizeof(in->city) || strpbrk(in->city, "\r\n"))))
        return ESP_ERR_INVALID_ARG;

    /* 只写出已设置的字段：未设置项不出现在文件里（读回时保持"未设置"语义） */
    char buf[1024];
    size_t used = 0;
    char num[8];

    if (in->wifi_valid) {
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "wifi_ssid=%s\n", in->wifi_ssid);
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "wifi_password=%s\n", in->wifi_password);
    }
    if (in->city_valid) {
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "city=%s\n", in->city);
    }
    if (in->interval_valid) {
        snprintf(num, sizeof(num), "%u", (unsigned)in->interval_minutes);
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "interval_minutes=%s\n", num);
    }
    if (in->volume_valid) {
        snprintf(num, sizeof(num), "%u", (unsigned)in->volume);
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "volume=%s\n", num);
    }
    if (in->brightness_valid) {
        snprintf(num, sizeof(num), "%u", (unsigned)in->brightness);
        used += (size_t)snprintf(buf + used, sizeof(buf) - used, "brightness=%s\n", num);
    }
    if (in->light_mode_valid) used += (size_t)snprintf(buf + used, sizeof(buf) - used, "light_mode=%u\n", (unsigned)in->light_mode);
    if (in->night_valid) used += (size_t)snprintf(buf + used, sizeof(buf) - used, "night_enabled=%u\n", in->night_enabled ? 1u : 0u);
    if (used >= sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }
#ifdef ESP_PLATFORM
    nvs_handle_t handle;
    esp_err_t err = nvs_open("cupmat_cfg", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_str(handle, "settings", buf);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
#else
    return write_slot_file(RES_SLOT_SETTINGS, buf, used);
#endif
}

esp_err_t storage_settings_read(storage_settings_t *out)
{
    if (s_settings_lock) xSemaphoreTakeRecursive(s_settings_lock, portMAX_DELAY);
    esp_err_t err = settings_read_unlocked(out);
    if (s_settings_lock) xSemaphoreGiveRecursive(s_settings_lock);
    return err;
}

esp_err_t storage_settings_write(const storage_settings_t *in)
{
    if (s_settings_lock) xSemaphoreTakeRecursive(s_settings_lock, portMAX_DELAY);
    esp_err_t err = settings_write_unlocked(in);
    if (s_settings_lock) xSemaphoreGiveRecursive(s_settings_lock);
    return err;
}

esp_err_t storage_settings_update(const storage_settings_t *patch)
{
    if (!patch) return ESP_ERR_INVALID_ARG;
    if (s_settings_lock) xSemaphoreTakeRecursive(s_settings_lock, portMAX_DELAY);
    storage_settings_t merged;
    esp_err_t err = settings_read_unlocked(&merged);
    if (err != ESP_OK && err != ESP_ERR_NOT_FOUND
#ifdef ESP_PLATFORM
        && err != ESP_ERR_NVS_NOT_FOUND
#endif
    ) goto done;
    if (err != ESP_OK) memset(&merged, 0, sizeof(merged));
    if (patch->wifi_valid) {
        memcpy(merged.wifi_ssid, patch->wifi_ssid, sizeof(merged.wifi_ssid));
        memcpy(merged.wifi_password, patch->wifi_password, sizeof(merged.wifi_password));
        merged.wifi_valid = true;
    }
    if (patch->city_valid) { memcpy(merged.city, patch->city, sizeof(merged.city)); merged.city_valid = true; }
#define MERGE(field, valid) if (patch->valid) { merged.field = patch->field; merged.valid = true; }
    MERGE(interval_minutes, interval_valid)
    MERGE(volume, volume_valid)
    MERGE(brightness, brightness_valid)
    MERGE(light_mode, light_mode_valid)
    MERGE(night_enabled, night_valid)
#undef MERGE
    err = settings_write_unlocked(&merged);
done:
    if (s_settings_lock) xSemaphoreGiveRecursive(s_settings_lock);
    return err;
}

/* ---------------- 兼容接口 ---------------- */

esp_err_t storage_read_countdown_s(unsigned *out_s)
{
    if (out_s == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    storage_settings_t st;
    if (storage_settings_read(&st) == ESP_OK && st.interval_valid &&
        st.interval_minutes >= 5 && st.interval_minutes <= 180) {
        *out_s = (unsigned)st.interval_minutes * 60u;
        return ESP_OK;
    }

    *out_s = APP_DEMO_MODE ? 10u : APP_COUNTDOWN_DEFAULT_S;
    return ESP_OK;
}