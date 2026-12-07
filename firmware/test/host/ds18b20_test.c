/*
 * DS18B20 纯逻辑主机端单元测试（CRC8 + 温度换算，无需硬件）
 *
 * 编译运行（在 firmware 目录下）：
 *   gcc -std=gnu11 -Wall -Wextra -Werror \
 *       -I components/bsp_ds18b20/include \
 *       components/bsp_ds18b20/ds18b20_convert.c test/host/ds18b20_test.c \
 *       -o build_host_ds18b20_test && ./build_host_ds18b20_test
 */
#include <stdio.h>

#include "ds18b20_convert.h"

static int g_fail_count = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL @ line %d: %s\n", __LINE__, #cond);            \
            g_fail_count++;                                             \
        }                                                               \
    } while (0)

/* 1. CRC8：使用广泛流传的真实 25°C 暂存器读数验证
 *    [50 05 4B 46 7F FF 0C 10] 的 CRC 应为 0x1C；含 CRC 的完整帧归零 */
static void test_crc8(void)
{
    printf("[1] CRC8\n");
    const uint8_t sp25[8] = { 0x50, 0x05, 0x4B, 0x46, 0x7F, 0xFF, 0x0C, 0x10 };
    CHECK(ds18b20_crc8(sp25, 8) == 0x1C);

    uint8_t frame[9] = { 0x50, 0x05, 0x4B, 0x46, 0x7F, 0xFF, 0x0C, 0x10, 0x1C };
    CHECK(ds18b20_crc8(frame, 9) == 0x00); /* 含 CRC 的完整帧必须归零 */

    CHECK(ds18b20_crc8(NULL, 0) == 0x00);
    const uint8_t b = 0xCC;
    CHECK(ds18b20_crc8(&b, 1) == 0x69);

    /* 单比特翻转必须被检出 */
    frame[3] ^= 0x01;
    CHECK(ds18b20_crc8(frame, 9) != 0x00);
}

/* 2. 原始值到摄氏温度（分辨率 0.0625°C） */
static void test_raw_to_c(void)
{
    printf("[2] 温度换算\n");
    CHECK(ds18b20_raw_to_c(0x90, 0x01) > 24.99f && ds18b20_raw_to_c(0x90, 0x01) < 25.01f); /* 25.0 */
    CHECK(ds18b20_raw_to_c(0x91, 0x01) > 25.05f && ds18b20_raw_to_c(0x91, 0x01) < 25.08f); /* 25.0625 */
    CHECK(ds18b20_raw_to_c(0x5E, 0xFF) > -10.13f && ds18b20_raw_to_c(0x5E, 0xFF) < -10.12f); /* -10.125 */
    CHECK(ds18b20_raw_to_c(0x50, 0x05) > 84.99f && ds18b20_raw_to_c(0x50, 0x05) < 85.01f); /* 85.0 上电默认 */
    CHECK(ds18b20_raw_to_c(0x00, 0x00) == 0.0f);
}

int main(void)
{
    printf("== DS18B20 主机端测试 ==\n");
    test_crc8();
    test_raw_to_c();

    if (g_fail_count == 0) {
        printf("ALL PASS\n");
        return 0;
    }
    printf("%d 项失败\n", g_fail_count);
    return 1;
}