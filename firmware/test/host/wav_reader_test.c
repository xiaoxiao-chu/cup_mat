/*
 * WAV 解析与 PCM 转换主机端单元测试（不需要 ESP32 硬件）
 *
 * 编译运行（在 cup_mat_fw 目录下，需要 gcc）：
 *   gcc -std=c11 -Wall -Wextra -Werror \
 *       -I test/host/mock -I components/voice/include \
 *       components/voice/wav_reader.c components/voice/pcm_convert.c \
 *       test/host/wav_reader_test.c -o build_host_wav_test && ./build_host_wav_test
 *
 * 注意：-I test/host/mock 提供 esp_err.h 的主机替身（仅错误码定义）。
 *
 * 覆盖场景：
 *   1. 真实内置音效（sounds 目录下的 wav 文件）解析：参数与数据区正确、int16 对齐
 *   2. 合成 WAV 正常解析
 *   3. 异常输入拒收：长度不足 / 非 RIFF / data 越界 / 缺 data / fmt 过短 / NULL
 *   4. PCM 转换：中点、满幅、50% 音量、音量 0、超界音量、全值域扫描
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pcm_convert.h"
#include "wav_reader.h"

static int g_fail_count = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL @ line %d: %s\n", __LINE__, #cond);            \
            g_fail_count++;                                             \
        }                                                               \
    } while (0)

static uint8_t *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        printf("无法打开 %s（请在 cup_mat_fw 目录下运行）\n", path);
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    const long size = ftell(f);
    if (size <= 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);

    uint8_t *buf = malloc((size_t)size);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (size_t)size;
    return buf;
}

/* 1. 真实内置音效解析 */
static void test_real_wavs(void)
{
    printf("[1] 真实内置音效解析\n");
    const char *files[] = {
        "components/voice/sounds/boot.wav",
        "components/voice/sounds/beep.wav",
        "components/voice/sounds/bell.wav",
    };

    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        size_t len = 0;
        uint8_t *buf = read_file(files[i], &len);
        CHECK(buf != NULL);
        if (buf == NULL) {
            continue;
        }

        wav_info_t info;
        memset(&info, 0, sizeof(info));
        CHECK(wav_parse(buf, len, &info) == ESP_OK);
        CHECK(info.format == 1);
        CHECK(info.channels == 1);
        CHECK(info.sample_rate == 22050);
        CHECK(info.bits_per_sample == 16);
        CHECK(info.pcm_bytes == len - 44);       /* 标准 44 字节头 */
        CHECK(((uintptr_t)info.pcm) % 2 == 0);   /* int16 访问需 2 字节对齐 */
        CHECK(info.pcm_bytes > 0 && info.pcm_bytes <= len);

        free(buf);
    }
}

/* 按标准 44 字节头构造合成 WAV（小端） */
static void build_wav(uint8_t *buf, uint32_t data_len)
{
    memcpy(buf + 0, "RIFF", 4);
    const uint32_t riff_len = 36 + data_len;
    memcpy(buf + 4, &riff_len, 4);
    memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    const uint32_t fmt_len = 16;
    memcpy(buf + 16, &fmt_len, 4);
    const uint16_t format = 1;
    memcpy(buf + 20, &format, 2);
    const uint16_t channels = 1;
    memcpy(buf + 22, &channels, 2);
    const uint32_t sr = 22050;
    memcpy(buf + 24, &sr, 4);
    const uint32_t byte_rate = sr * 2;
    memcpy(buf + 28, &byte_rate, 4);
    const uint16_t block_align = 2;
    memcpy(buf + 32, &block_align, 2);
    const uint16_t bits = 16;
    memcpy(buf + 34, &bits, 2);
    memcpy(buf + 36, "data", 4);
    memcpy(buf + 40, &data_len, 4);
}

/* 2. 合成 WAV 正常解析 */
static void test_synthetic(void)
{
    printf("[2] 合成 WAV 解析\n");
    uint8_t buf[44 + 100];
    memset(buf, 0, sizeof(buf));
    build_wav(buf, 100);

    wav_info_t info;
    CHECK(wav_parse(buf, sizeof(buf), &info) == ESP_OK);
    CHECK(info.pcm == buf + 44);
    CHECK(info.pcm_bytes == 100);
}

/* 3. 异常输入拒收 */
static void test_reject(void)
{
    printf("[3] 异常输入拒收\n");
    uint8_t buf[44 + 100];
    memset(buf, 0, sizeof(buf));
    wav_info_t info;

    CHECK(wav_parse(buf, 8, &info) == ESP_ERR_INVALID_ARG);          /* 长度不足 */

    build_wav(buf, 100);
    buf[0] = 'X';
    CHECK(wav_parse(buf, sizeof(buf), &info) == ESP_ERR_INVALID_RESPONSE); /* 非 RIFF */

    build_wav(buf, 100);
    buf[40] = 0xFF;
    buf[41] = 0xFF;
    CHECK(wav_parse(buf, sizeof(buf), &info) == ESP_ERR_INVALID_SIZE); /* data 越界 */

    build_wav(buf, 100);
    memcpy(buf + 36, "junk", 4);
    CHECK(wav_parse(buf, sizeof(buf), &info) == ESP_ERR_NOT_FOUND);    /* 缺 data */

    build_wav(buf, 100);
    const uint32_t short_fmt = 8;
    memcpy(buf + 16, &short_fmt, 4);
    CHECK(wav_parse(buf, sizeof(buf), &info) == ESP_ERR_INVALID_SIZE); /* fmt 过短 */

    build_wav(buf, 100);
    CHECK(wav_parse(NULL, sizeof(buf), &info) == ESP_ERR_INVALID_ARG); /* NULL 参数 */
    CHECK(wav_parse(buf, sizeof(buf), NULL) == ESP_ERR_INVALID_ARG);
}

/* 4. PCM 转换 */
static void test_pcm_convert(void)
{
    printf("[4] PCM 16bit->8bit 转换\n");
    const int16_t in[4] = {0, 32767, -32768, 16384};
    uint8_t out[4];

    pcm16_to_u8_volume(in, 4, 100, out);
    CHECK(out[0] == 128); /* 0 -> 中点 */
    CHECK(out[1] == 255); /* 正满幅 */
    CHECK(out[2] == 0);   /* 负满幅 */
    CHECK(out[3] == 192); /* 16384 >> 8 = 64，+128 */

    pcm16_to_u8_volume(in, 4, 0, out); /* 音量 0 = 全静音 */
    CHECK(out[0] == 128 && out[1] == 128 && out[2] == 128 && out[3] == 128);

    pcm16_to_u8_volume(in, 4, 50, out); /* 50% 音量 */
    CHECK(out[1] == 191); /* (32767*128)>>8=16383，>>8=63，+128 */
    CHECK(out[3] == 160); /* (16384*128)>>8=8192，>>8=32，+128 */

    pcm16_to_u8_volume(in, 4, 200, out); /* 超界音量按 100% 处理 */
    CHECK(out[1] == 255);

    /* 全值域扫描：转换结果随输入单调不减（音量函数单调性的数学性质） */
    int ok = 1;
    int16_t s = -32768;
    uint8_t prev = 0;
    uint8_t cur = 0;
    pcm16_to_u8_volume(&s, 1, 100, &prev);
    for (int32_t v = -32768 + 257; v <= 32767; v += 257) {
        s = (int16_t)v;
        pcm16_to_u8_volume(&s, 1, 100, &cur);
        if (cur < prev) {
            ok = 0;
            break;
        }
        prev = cur;
    }
    CHECK(ok);

    pcm16_to_u8_volume(NULL, 4, 100, out);  /* NULL 安全 */
    pcm16_to_u8_volume(in, 0, 100, out);    /* 0 个采样安全 */
}

/* 5. 流式解析：data 内容不在缓冲内也能定位 */
static void test_wav_stream(void)
{
    printf("[5] 流式 WAV 解析\n");
    wav_stream_info_t wi;
    size_t len = 0;
    uint8_t *wav = read_file("components/voice/sounds/beep.wav", &len);
    CHECK(wav != NULL);
    if (wav != NULL) {
        /* 只喂头部 64 字节（data 内容不在缓冲内） */
        CHECK(wav_parse_stream(wav, 64, &wi) == ESP_OK);
        CHECK(wi.format == 1 && wi.channels == 1);
        CHECK(wi.sample_rate == 22050 && wi.bits_per_sample == 16);
        CHECK(wi.data_offset == 44);          /* 标准 44 字节头 */
        CHECK(wi.data_len == len - 44);
        /* 头截断在 fmt 块中间：必须报错 */
        CHECK(wav_parse_stream(wav, 20, &wi) != ESP_OK);
        free(wav);
    }

    /* 构造带 LIST 填充块的 WAV：chunk 遍历必须跳过它 */
    uint8_t buf[128];
    memset(buf, 0, sizeof(buf));
    memcpy(buf + 0, "RIFF", 4);
    memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    uint32_t sz = 16;
    memcpy(buf + 16, &sz, 4);
    buf[20] = 1; /* PCM */
    buf[22] = 1; /* mono */
    uint32_t sr = 22050;
    memcpy(buf + 24, &sr, 4);
    buf[34] = 16; /* bits */
    memcpy(buf + 36, "LIST", 4);
    uint32_t lsz = 8;
    memcpy(buf + 40, &lsz, 4);
    memset(buf + 44, 0xAB, 8);
    memcpy(buf + 52, "data", 4);
    uint32_t dsz = 1000; /* 数据不在缓冲内 */
    memcpy(buf + 56, &dsz, 4);
    CHECK(wav_parse_stream(buf, 60, &wi) == ESP_OK);
    CHECK(wi.data_offset == 60);
    CHECK(wi.data_len == 1000);

    /* 无 data 块 */
    CHECK(wav_parse_stream(buf, 52, &wi) == ESP_ERR_NOT_FOUND);
}

int main(void)
{
    test_real_wavs();
    test_synthetic();
    test_reject();
    test_pcm_convert();
    test_wav_stream();

    if (g_fail_count == 0) {
        printf("ALL PASS\n");
        return 0;
    }
    printf("%d 项失败\n", g_fail_count);
    return 1;
}