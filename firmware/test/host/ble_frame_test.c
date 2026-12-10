/*
 * BLE 帧层主机端单元测试（对齐 App BleProtocolCodec 的 v0.1 协议）
 *
 * 测试向量由 Python 按 App 的 encodeFrame 算法生成（交叉验证两端一致）。
 * 编译运行（在 firmware 目录下）：
 *   gcc -std=gnu11 -Wall -Wextra -Werror \
 *       -I test/host/mock -I components/ble/include \
 *       components/ble/ble_frame.c test/host/ble_frame_test.c \
 *       -o build_host_ble_frame_test && ./build_host_ble_frame_test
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

/* Python 按 App 算法生成的已知帧：get_device_info 请求（35 字节） */
static const uint8_t k_get_dev_info[] = {
    0xAA, 0x55, 0x01, 0x01, 0x00, 0x01, 0x00, 0x19,
    0x7B, 0x22, 0x63, 0x6D, 0x64, 0x22, 0x3A, 0x22, 0x67, 0x65, 0x74, 0x5F,
    0x64, 0x65, 0x76, 0x69, 0x63, 0x65, 0x5F, 0x69, 0x6E, 0x66, 0x6F, 0x22, 0x7D,
    0x0B, 0x13,
};

/* 已知帧：DATA_CHUNK（taskId=t1, seq=1, offset=0, data="DATA"，27 字节） */
static const uint8_t k_data_chunk[] = {
    0xAA, 0x55, 0x01, 0x04, 0x00, 0x07, 0x00, 0x11,
    0x02, 0x74, 0x31, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04,
    0x44, 0x41, 0x54, 0x41,
    0x6B, 0x2C,
};

/* 1. CRC 与已知向量 */
static void test_known_vectors(void)
{
    printf("[1] 已知向量（App 算法交叉验证）\n");
    CHECK(ble_crc16(k_get_dev_info, sizeof(k_get_dev_info) - 2) == 0x0B13);

    ble_frame_t f;
    CHECK(ble_frame_parse(k_get_dev_info, sizeof(k_get_dev_info), &f) ==
          (int)sizeof(k_get_dev_info));
    CHECK(f.type == BLE_TYPE_CMD_REQ);
    CHECK(f.req_id == 1);
    CHECK(f.payload_len == 25);
    CHECK(memcmp(f.payload, "{\"cmd\":\"get_device_info\"}", 25) == 0);

    /* 编码结果必须与已知向量逐字节一致 */
    uint8_t out[128];
    const size_t n = ble_frame_encode(out, sizeof(out), BLE_TYPE_CMD_REQ, 1,
                                      "{\"cmd\":\"get_device_info\"}", 25);
    CHECK(n == sizeof(k_get_dev_info));
    CHECK(memcmp(out, k_get_dev_info, n) == 0);

    /* 空载荷帧（CRC 0xDEAA） */
    const size_t n2 = ble_frame_encode(out, sizeof(out), BLE_TYPE_CMD_REQ, 0xFFFF, NULL, 0);
    CHECK(n2 == 10);
    CHECK(out[8] == 0xDE && out[9] == 0xAA);
}

/* 2. 数据块帧解析 */
static void test_data_chunk(void)
{
    printf("[2] 数据块帧解析\n");
    ble_frame_t f;
    CHECK(ble_frame_parse(k_data_chunk, sizeof(k_data_chunk), &f) == (int)sizeof(k_data_chunk));
    CHECK(f.type == BLE_TYPE_DATA_CHUNK);
    CHECK(f.req_id == 7);

    ble_data_chunk_t c;
    CHECK(ble_frame_parse_data_chunk(&f, &c) == ESP_OK);
    CHECK(strcmp(c.task_id, "t1") == 0);
    CHECK(c.sequence == 1);
    CHECK(c.offset == 0);
    CHECK(c.data_len == 4);
    CHECK(memcmp(c.data, "DATA", 4) == 0);

    /* 非法：taskId 长度为 0 */
    uint8_t bad[64];
    const size_t bn = ble_frame_encode(bad, sizeof(bad), BLE_TYPE_DATA_CHUNK, 1,
                                       (const uint8_t[]){ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, 11);
    CHECK(bn > 0);
    ble_frame_t bf;
    CHECK(ble_frame_parse(bad, bn, &bf) == (int)bn);
    CHECK(ble_frame_parse_data_chunk(&bf, &c) != ESP_OK);

    /* 非法：数据长度字段与实际不符 */
    uint8_t mis[64];
    const size_t mn = ble_frame_encode(mis, sizeof(mis), BLE_TYPE_DATA_CHUNK, 1,
                                       (const uint8_t[]){ 1, 'a', 0, 0, 0, 1, 0, 0, 0, 0, 0, 5, 'x' },
                                       13);
    CHECK(mn > 0);
    CHECK(ble_frame_parse(mis, mn, &bf) == (int)mn);
    CHECK(ble_frame_parse_data_chunk(&bf, &c) != ESP_OK);
}

/* 3. 流式重组：半帧 / 粘包 / 垃圾前缀 / 坏 CRC 重同步 */
static void test_stream(void)
{
    printf("[3] 流式重组\n");
    ble_stream_t s;
    ble_frame_t f;
    uint8_t frame2[128];
    const size_t n2 = ble_frame_encode(frame2, sizeof(frame2), BLE_TYPE_CMD_REQ, 2,
                                       "{\"cmd\":\"get_reminder\"}", 21);

    /* 半帧分两次 */
    memset(&s, 0, sizeof(s));
    CHECK(ble_stream_feed(&s, k_get_dev_info, 10, &f) == 0);
    CHECK(ble_stream_feed(&s, k_get_dev_info + 10, sizeof(k_get_dev_info) - 10, &f) == 1);
    CHECK(f.req_id == 1);

    /* 粘包：两帧一次喂入，循环取出 */
    memset(&s, 0, sizeof(s));
    uint8_t both[256];
    memcpy(both, k_get_dev_info, sizeof(k_get_dev_info));
    memcpy(both + sizeof(k_get_dev_info), frame2, n2);
    CHECK(ble_stream_feed(&s, both, sizeof(k_get_dev_info) + n2, &f) == 1);
    CHECK(f.req_id == 1);
    CHECK(ble_stream_feed(&s, NULL, 0, &f) == 1);
    CHECK(f.req_id == 2);

    /* 垃圾前缀后重同步 */
    memset(&s, 0, sizeof(s));
    const uint8_t junk[5] = { 0x00, 0xAA, 0x00, 0x55, 0x01 };
    CHECK(ble_stream_feed(&s, junk, sizeof(junk), &f) == 0);
    CHECK(ble_stream_feed(&s, k_get_dev_info, sizeof(k_get_dev_info), &f) == 1);
    CHECK(f.req_id == 1);

    /* 坏 CRC：丢弃并重同步，随后好帧可解析 */
    uint8_t bad[64];
    memcpy(bad, k_get_dev_info, sizeof(k_get_dev_info));
    bad[12] ^= 0xFF;
    memset(&s, 0, sizeof(s));
    CHECK(ble_stream_feed(&s, bad, sizeof(k_get_dev_info), &f) == -1);
    CHECK(ble_stream_feed(&s, k_get_dev_info, sizeof(k_get_dev_info), &f) == 1);
    CHECK(f.req_id == 1);
}

int main(void)
{
    printf("== BLE 帧层主机端测试（App 协议 v0.1）==\n");
    test_known_vectors();
    test_data_chunk();
    test_stream();

    if (g_fail_count == 0) {
        printf("ALL PASS\n");
        return 0;
    }
    printf("%d 项失败\n", g_fail_count);
    return 1;
}