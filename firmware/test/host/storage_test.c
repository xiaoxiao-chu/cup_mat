/*
 * 存储服务主机端单元测试（真实 FatFs + RAM 盘，无需硬件）
 *
 * 覆盖：自动格式化、槽位扫描、分块上传、头/CRC 校验、原子替换、
 *       取消上传、设置读写、倒计时映射、异常输入拒收。
 *
 * 编译运行（在 firmware 目录下）：
 *   需要先构建过一次固件（生成 build/config/sdkconfig.h，供 FatFs 配置）。
 *   IDF=<ESP-IDF 路径> sh test/host/run_storage_test.sh
 * 或手动：
 *   gcc -std=gnu11 -Wall -Wextra -Werror -pthread \
 *       -I build/config -I test/host/mock \
 *       -I components/common/include -I components/storage/include \
 *       -I $IDF/components/fatfs/src -I $IDF/components/fatfs/diskio \
 *       $IDF/components/fatfs/src/ff.c $IDF/components/fatfs/src/ffunicode.c \
 *       $IDF/components/fatfs/diskio/diskio.c $IDF/components/fatfs/port/linux/ffsystem.c \
 *       components/storage/storage.c components/storage/resource_format.c \
 *       test/host/ram_diskio.c test/host/storage_test.c -o build_host_storage_test \
 *   && ./build_host_storage_test
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "resource_format.h"
#include "storage.h"
#include "ff.h"

/* ram_diskio.c 提供 */
extern uint8_t *ram_disk_buffer(void);
extern void ram_disk_erase_all(void);

static int g_fail_count = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL @ line %d: %s\n", __LINE__, #cond);            \
            g_fail_count++;                                             \
        }                                                               \
    } while (0)

/* 构造槽位文件（模拟 App / 资源工具产物）：返回总长（0 表示失败） */
static size_t build_slot_file(uint8_t *out, size_t cap, uint16_t slot_id,
                              const void *payload, size_t len, bool corrupt_crc)
{
    resource_slot_t meta;
    char rel[32];
    if (!resource_slot_resolve(slot_id, &meta, rel, sizeof(rel))) {
        return 0;
    }
    if (RES_HEADER_SIZE + len > cap) {
        return 0;
    }

    uint32_t crc = RES_CRC32_FINAL(res_crc32_update(RES_CRC32_INIT, payload, len));
    if (corrupt_crc) {
        crc ^= 0x5A5A5A5Au;
    }
    const uint8_t ch = (meta.file_type == RES_TYPE_WAV) ? 1 : 0;
    const uint8_t bits = (meta.file_type == RES_TYPE_WAV) ? 16 : 0;
    const uint32_t rate = (meta.file_type == RES_TYPE_WAV) ? 22050 : 0;

    resource_header_build(out, slot_id, meta.file_type, meta.width, meta.height,
                          ch, bits, rate, (uint32_t)len, crc);
    memcpy(out + RES_HEADER_SIZE, payload, len);
    return RES_HEADER_SIZE + len;
}

/* 按 chunk 字节分块走完整上传事务 */
static esp_err_t upload_chunked(uint16_t slot_id, const uint8_t *file, size_t len, size_t chunk)
{
    storage_upload_t *u = NULL;
    esp_err_t err = storage_upload_begin(slot_id, (uint32_t)len, &u);
    if (err != ESP_OK) {
        return err;
    }
    for (size_t off = 0; off < len; off += chunk) {
        size_t n = (off + chunk <= len) ? chunk : (len - off);
        err = storage_upload_write(u, (uint32_t)off, file + off, n);
        if (err != ESP_OK) {
            storage_upload_abort(u);
            return err;
        }
    }
    return storage_upload_finish(u);
}

/* 读回槽位载荷，返回字节数 */
static size_t read_payload(uint16_t slot_id, uint8_t *buf, size_t cap)
{
    storage_file_t *f = NULL;
    if (storage_open_read(slot_id, &f) != ESP_OK) {
        return 0;
    }
    size_t total = 0;
    while (total < cap) {
        size_t got = 0;
        if (storage_read(f, buf + total, cap - total, &got) != ESP_OK || got == 0) {
            break;
        }
        total += got;
    }
    storage_close(f);
    return total;
}

/* 1. 空盘首次初始化：自动格式化 + 目录骨架 + 槽位全缺失 */
static void test_init_empty(void)
{
    printf("[1] 空盘初始化（自动格式化）\n");
    ram_disk_erase_all();
    CHECK(ram_disk_buffer() != NULL);

    CHECK(storage_init() == ESP_OK);
    CHECK(storage_is_mounted());

    size_t missing = 0;
    CHECK(storage_check_all(NULL, 0, &missing) == ESP_OK);
    CHECK(missing == RES_SLOT_COUNT);

    bool exists = true;
    CHECK(storage_slot_query(RES_SLOT_SETTINGS, &exists, NULL) == ESP_OK);
    CHECK(!exists);

    uint64_t free_bytes = 0;
    CHECK(storage_get_free_bytes(&free_bytes) == ESP_OK);
    CHECK(free_bytes > 6u * 1024u * 1024u); /* 空卷接近 8MB */
}

/* 2. 上传设置文件并读回 */
static void test_upload_and_read(void)
{
    printf("[2] 分块上传与读回\n");
    const char *text = "volume=60\nbrightness=40\n";
    uint8_t file[256];
    const size_t total = build_slot_file(file, sizeof(file), RES_SLOT_SETTINGS,
                                         text, strlen(text), false);
    CHECK(total == RES_HEADER_SIZE + strlen(text));

    /* 16 字节一块上传（模拟 BLE 小分块，覆盖头/载荷跨块边界） */
    CHECK(upload_chunked(RES_SLOT_SETTINGS, file, total, 16) == ESP_OK);

    bool exists = false;
    uint32_t file_len = 0;
    CHECK(storage_slot_query(RES_SLOT_SETTINGS, &exists, &file_len) == ESP_OK);
    CHECK(exists);
    CHECK(file_len == total);

    uint8_t readback[256];
    const size_t n = read_payload(RES_SLOT_SETTINGS, readback, sizeof(readback));
    CHECK(n == strlen(text));
    CHECK(memcmp(readback, text, n) == 0);
}

/* 2b. upload_verify 全文件 CRC 校验 */
static void test_upload_verify(void)
{
    printf("[2b] 上传校验（verify）\n");
    const char *text = "interval_minutes=30\n";
    uint8_t file[256];
    const size_t total = build_slot_file(file, sizeof(file), RES_SLOT_SETTINGS,
                                         text, strlen(text), false);
    const uint32_t full_crc = RES_CRC32_FINAL(res_crc32_update(RES_CRC32_INIT, file, total));

    storage_upload_t *u = NULL;
    CHECK(storage_upload_begin(RES_SLOT_SETTINGS, (uint32_t)total, &u) == ESP_OK);
    CHECK(storage_upload_write(u, 0, file, total) == ESP_OK);
    CHECK(storage_upload_verify(u, full_crc ^ 0xFFFFFFFFu) == ESP_ERR_INVALID_CRC);
    CHECK(storage_upload_verify(u, full_crc) == ESP_OK);
    CHECK(storage_upload_finish(u) == ESP_OK);

    storage_settings_t st;
    CHECK(storage_settings_read(&st) == ESP_OK);
    CHECK(st.interval_valid && st.interval_minutes == 30);
}

/* 3. 设置读写与倒计时映射 */
static void test_settings_roundtrip(void)
{
    printf("[3] 设置读写\n");
    storage_settings_t st;
    CHECK(storage_settings_read(&st) == ESP_OK);
    /* 设置文件已被 [2b] 用例覆盖为仅含 interval_minutes=30 */
    CHECK(st.interval_valid && st.interval_minutes == 30);
    CHECK(!st.volume_valid);
    CHECK(!st.city_valid);

    memset(&st, 0, sizeof(st));
    strncpy(st.wifi_ssid, "TestWifi", sizeof(st.wifi_ssid) - 1);
    st.wifi_valid = true;
    st.volume = 75;
    st.volume_valid = true;
    st.interval_minutes = 45;
    st.interval_valid = true;
    CHECK(storage_settings_write(&st) == ESP_OK);

    storage_settings_t st2;
    CHECK(storage_settings_read(&st2) == ESP_OK);
    CHECK(st2.volume_valid && st2.volume == 75);
    CHECK(st2.wifi_valid && strcmp(st2.wifi_ssid, "TestWifi") == 0);

    CHECK(st2.interval_valid && st2.interval_minutes == 45);
    unsigned secs = 0;
    CHECK(storage_read_countdown_s(&secs) == ESP_OK);
    CHECK(secs == 45u * 60u);
}

/* 4. 异常拒收：坏 CRC / 非法槽位 / 超长 / 偏移错乱 / 头非法 */
static void test_upload_reject(void)
{
    printf("[4] 异常输入拒收\n");

    /* 坏 CRC：finish 必须拒绝，且旧资源不受影响 */
    const char *t = "volume=99\n";
    uint8_t bad[256];
    const size_t bl = build_slot_file(bad, sizeof(bad), RES_SLOT_SETTINGS, t, strlen(t), true);
    CHECK(upload_chunked(RES_SLOT_SETTINGS, bad, bl, 64) != ESP_OK);

    storage_settings_t st;
    CHECK(storage_settings_read(&st) == ESP_OK);
    CHECK(st.volume == 75); /* 仍是第 3 组写入的值 */

    /* 非法槽位 */
    storage_upload_t *u = NULL;
    CHECK(storage_upload_begin(5, 200, &u) == ESP_ERR_INVALID_ARG);
    /* 未定义槽位 63 */
    CHECK(storage_upload_begin(63, 200, &u) == ESP_ERR_INVALID_ARG);
    /* 超长（设置槽位上限 4096） */
    CHECK(storage_upload_begin(RES_SLOT_SETTINGS, 5000, &u) == ESP_ERR_INVALID_SIZE);
    /* 小于文件头 */
    CHECK(storage_upload_begin(RES_SLOT_SETTINGS, 64, &u) == ESP_ERR_INVALID_SIZE);

    /* 偏移错乱 */
    CHECK(storage_upload_begin(RES_SLOT_SETTINGS, 200, &u) == ESP_OK);
    uint8_t dummy[16] = { 0 };
    CHECK(storage_upload_write(u, 10, dummy, 16) == ESP_ERR_INVALID_ARG);
    CHECK(storage_upload_abort(u) == ESP_OK);

    /* 头魔数非法 */
    uint8_t bad2[256];
    const size_t bl2 = build_slot_file(bad2, sizeof(bad2), RES_SLOT_SETTINGS, t, strlen(t), false);
    memcpy(bad2, "XXXX", 4);
    CHECK(upload_chunked(RES_SLOT_SETTINGS, bad2, bl2, 64) != ESP_OK);
}

/* 5. 取消上传：临时文件清理、事务状态复位 */
static void test_abort(void)
{
    printf("[5] 取消上传\n");
    const char *t = "city=Beijing\n";
    uint8_t file[256];
    const size_t total = build_slot_file(file, sizeof(file), RES_SLOT_SETTINGS, t, strlen(t), false);

    storage_upload_t *u = NULL;
    CHECK(storage_upload_begin(RES_SLOT_SETTINGS, (uint32_t)total, &u) == ESP_OK);
    CHECK(storage_upload_write(u, 0, file, total / 2) == ESP_OK);
    CHECK(storage_upload_abort(u) == ESP_OK);

    /* 状态已复位：可立即开始新事务；设置内容未变 */
    CHECK(storage_upload_begin(RES_SLOT_SETTINGS, (uint32_t)total, &u) == ESP_OK);
    CHECK(storage_upload_abort(u) == ESP_OK);

    storage_settings_t st;
    CHECK(storage_settings_read(&st) == ESP_OK);
    CHECK(!st.city_valid);
}

/* 6. 语音槽位：合法 WAV 载荷上传与缺失查询 */
static void test_wav_slot(void)
{
    printf("[6] 语音槽位（WAV）\n");

    /* 构造最小 WAV 载荷（44 字节 RIFF 头 + 32 字节数据） */
    uint8_t wav[44 + 32];
    memset(wav, 0, sizeof(wav));
    memcpy(wav + 0, "RIFF", 4);
    memcpy(wav + 8, "WAVE", 4);
    memcpy(wav + 12, "fmt ", 4);
    memcpy(wav + 36, "data", 4);
    wav[4] = sizeof(wav) - 8; wav[16] = 16; wav[20] = 1; wav[22] = 1;
    wav[24] = 0x22; wav[25] = 0x56; /* 22050 */
    wav[28] = 0x44; wav[29] = 0xAC; /* 44100 */
    wav[32] = 2; wav[34] = 16; wav[40] = 32;

    uint8_t file[512];
    const size_t total = build_slot_file(file, sizeof(file), 13, wav, sizeof(wav), false);
    CHECK(upload_chunked(13, file, total, 200) == ESP_OK);

    uint8_t readback[128];
    const size_t n = read_payload(13, readback, sizeof(readback));
    CHECK(n == sizeof(wav));
    CHECK(memcmp(readback + 0, "RIFF", 4) == 0);

    /* 未上传的语音槽位返回 NOT_FOUND */
    storage_file_t *f = NULL;
    CHECK(storage_open_read(11, &f) == ESP_ERR_NOT_FOUND);

    size_t missing = 0;
    CHECK(storage_check_all(NULL, 0, &missing) == ESP_OK);
    CHECK(missing == RES_SLOT_COUNT - 2); /* 已上传设置与 V3 */
}

int main(void)
{
    printf("== storage 主机端测试（真实 FatFs + RAM 盘）==\n");

    test_init_empty();
    test_upload_and_read();
    test_upload_verify();
    test_settings_roundtrip();
    test_upload_reject();
    test_abort();
    test_wav_slot();
    /* Backup exists but target does not: simulate interruption between the two renames. */
    CHECK(f_rename("0:/cfg/setting.txt", "0:/upload/slot_62.bak") == FR_OK);
    CHECK(storage_init() == ESP_OK);
    storage_settings_t recovered;
    CHECK(storage_settings_read(&recovered) == ESP_OK);
    CHECK(f_stat("0:/upload/slot_62.bak", &(FILINFO){0}) == FR_NO_FILE);
    /* Local configuration writes cannot truncate a concurrent BLE upload temp file. */
    storage_upload_t *pending = NULL;
    const char *payload = "city=Wuhan\n";
    uint8_t resource[256];
    size_t length = build_slot_file(resource, sizeof(resource), RES_SLOT_SETTINGS, payload, strlen(payload), false);
    CHECK(storage_upload_begin(RES_SLOT_SETTINGS, (uint32_t)length, &pending) == ESP_OK);
    CHECK(storage_upload_write(pending, 0, resource, 16) == ESP_OK);
    storage_settings_t patch = {.volume = 25, .volume_valid = true};
    CHECK(storage_settings_update(&patch) == ESP_OK);
    CHECK(storage_upload_write(pending, 16, resource + 16, length - 16) == ESP_OK);
    CHECK(storage_upload_finish(pending) == ESP_OK);

    if (g_fail_count == 0) {
        printf("ALL PASS\n");
        return 0;
    }
    printf("%d 项失败\n", g_fail_count);
    return 1;
}