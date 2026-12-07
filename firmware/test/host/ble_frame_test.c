/*
 * BLE 帧编解码与流重组主机端单元测试（纯逻辑，无需硬件）
 *
 * 编译运行（在 firmware 目录下）：
 *   gcc -std=gnu11 -Wall -Wextra -Werror \
 *       -I test/host/mock -I components/ble/include -I components/storage/include \
 *       components/ble/ble_frame.c components/storage/resource_format.c \
 *       test/host/ble_frame_test.c -o build_host_ble_frame_test && ./build_host_ble_frame_test
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ble_frame.h"

static int g_fail_count = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL @ line %d: %s\n", __LINE__, #cond);            \
            g_fail_count++;                                             \
        }                                                               \
    } while (0)

/* 1. 编码/解析往返 */
static void test_roundtrip(void)
{
    printf("[1] 编解码往返\n");
    uint8_t buf[300];
    ble_frame_t f;

    /* 普通帧 */
    const uint8_t payload[5] = { 1, 2, 3, 4, 5 };
    size_t n = ble_frame_encode(buf, sizeof(buf), BLE_CMD_UPLOAD_BEGIN, 0x21,
                                payload, sizeof(payload));
    CHECK(n == BLE_FRAME_OVERHEAD + sizeof(payload));
    CHECK(buf[0] == 0xA5 && buf[1] == 0x5A);
    CHECK(buf[2] == BLE_PROTO_VERSION);
    CHECK(buf[3] == BLE_CMD_UPLOAD_BEGIN);
    CHECK(buf[4] == 0x21);

    CHECK(ble_frame_parse(buf, n, &f) == (int)n);
    CHECK(f.cmd == BLE_CMD_UPLOAD_BEGIN && f.seq == 0x21);
    CHECK(f.payload_len == sizeof(payload));
    CHECK(memcmp(f.payload, payload, sizeof(payload)) == 0);

    /* 空载荷帧 */
    n = ble_frame_encode(buf, sizeof(buf), BLE_CMD_GET_DEV_INFO, 0x01, NULL, 0);
    CHECK(n == BLE_FRAME_OVERHEAD);
    CHECK(ble_frame_parse(buf, n, &f) == (int)n);
    CHECK(f.payload_len == 0);

    /* 最大载荷帧（244 字节） */
    uint8_t big[BLE_FRAME_MAX_PAYLOAD];
    for (int i = 0; i < BLE_FRAME_MAX_PAYLOAD; i++) {
        big[i] = (uint8_t)i;
    }
    n = ble_frame_encode(buf, sizeof(buf), BLE_CMD_UPLOAD_CHUNK, 0x7F,
                         big, BLE_FRAME_MAX_PAYLOAD);
    CHECK(n == BLE_FRAME_OVERHEAD + BLE_FRAME_MAX_PAYLOAD);
    CHECK(n <= 255);
    CHECK(ble_frame_parse(buf, n, &f) == (int)n);
    CHECK(f.payload_len == BLE_FRAME_MAX_PAYLOAD);
    CHECK(memcmp(f.payload, big, BLE_FRAME_MAX_PAYLOAD) == 0);

    /* 超长载荷拒绝编码 */
    CHECK(ble_frame_encode(buf, sizeof(buf), BLE_CMD_UPLOAD_CHUNK, 0, big,
                           BLE_FRAME_MAX_PAYLOAD + 1) == 0);
}

/* 2. 流式重组：半帧 / 粘包 / 垃圾前缀 */
static void test_stream(void)
{
    printf("[2] 流式重组\n");
    ble_stream_t s;
    ble_frame_t f;
    uint8_t frame1[300];
    uint8_t frame2[300];

    const uint8_t p1[3] = { 0xAA, 0xBB, 0xCC };
    const size_t n1 = ble_frame_encode(frame1, sizeof(frame1), BLE_CMD_UPLOAD_BEGIN, 1, p1, 3);
    const size_t n2 = ble_frame_encode(frame2, sizeof(frame2), BLE_CMD_UPLOAD_FINISH, 2, NULL, 0);

    /* 半帧分两次喂入 */
    memset(&s, 0, sizeof(s));
    CHECK(ble_stream_feed(&s, frame1, n1 / 2, &f) == 0);
    CHECK(ble_stream_feed(&s, frame1 + n1 / 2, n1 - n1 / 2, &f) == 1);
    CHECK(f.cmd == BLE_CMD_UPLOAD_BEGIN && f.seq == 1);

    /* 粘包：两帧一次喂入 -> 先取出第一帧，再取第二帧 */
    memset(&s, 0, sizeof(s));
    uint8_t both[600];
    memcpy(both, frame1, n1);
    memcpy(both + n1, frame2, n2);
    CHECK(ble_stream_feed(&s, both, n1 + n2, &f) == 1);
    CHECK(f.cmd == BLE_CMD_UPLOAD_BEGIN);

    /* 再次 feed（无新数据）取出第二帧 */
    CHECK(ble_stream_feed(&s, NULL, 0, &f) == 1);
    CHECK(f.cmd == BLE_CMD_UPLOAD_FINISH && f.seq == 2);

    /* 垃圾前缀后重新同步 */
    memset(&s, 0, sizeof(s));
    uint8_t junk[16] = { 1, 2, 3, 0xA5, 0x00, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
    CHECK(ble_stream_feed(&s, junk, sizeof(junk), &f) == 0);
    CHECK(ble_stream_feed(&s, frame2, n2, &f) == 1);
    CHECK(f.cmd == BLE_CMD_UPLOAD_FINISH);
}

/* 3. 损坏帧拒绝 */
static void test_corruption(void)
{
    printf("[3] 损坏帧拒收\n");
    uint8_t buf[300];
    ble_frame_t f;
    uint8_t payload[10] = { 0 };

    size_t n = ble_frame_encode(buf, sizeof(buf), BLE_CMD_CFG_NETWORK, 9, payload, 10);

    /* 翻转一个载荷字节：CRC 不匹配 */
    uint8_t bad_crc[300];
    memcpy(bad_crc, buf, n);
    bad_crc[9] ^= 0xFF;
    CHECK(ble_frame_parse(bad_crc, n, &f) == -1);

    /* 版本错误 */
    uint8_t bad_ver[300];
    memcpy(bad_ver, buf, n);
    bad_ver[2] = 0x7F;
    CHECK(ble_frame_parse(bad_ver, n, &f) == -1);

    /* 长度字段超限 */
    uint8_t bad_len[300];
    memcpy(bad_len, buf, n);
    bad_len[5] = 0xFF;
    bad_len[6] = 0x00; /* 255 > 244 */
    CHECK(ble_frame_parse(bad_len, n, &f) == -1);

    /* 数据不完整 */
    CHECK(ble_frame_parse(buf, n - 1, &f) == 0);

    /* 流式：坏帧后能恢复（丢失一个字节重同步，最终丢弃坏帧、解析出好帧） */
    ble_stream_t s;
    memset(&s, 0, sizeof(s));
    const int r = ble_stream_feed(&s, bad_crc, n, &f);
    CHECK(r == -1);
    CHECK(ble_stream_feed(&s, buf, n, &f) == 1);
    CHECK(f.cmd == BLE_CMD_CFG_NETWORK);
}

int main(void)
{
    printf("== BLE 帧层主机端测试 ==\n");
    test_roundtrip();
    test_stream();
    test_corruption();

    if (g_fail_count == 0) {
        printf("ALL PASS\n");
        return 0;
    }
    printf("%d 项失败\n", g_fail_count);
    return 1;
}