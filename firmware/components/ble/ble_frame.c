/*
 * BLE 帧编解码与流式重组（纯逻辑实现）
 *
 * CRC32 与资源文件校验共用同一算法（IEEE 802.3），复用 storage 组件的
 * resource_format 模块。
 */
#include "ble_frame.h"

#include <string.h>

#include "resource_format.h"

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

size_t ble_frame_encode(uint8_t *out, size_t cap, uint8_t cmd, uint8_t seq,
                        const void *payload, uint16_t len)
{
    if (out == NULL || len > BLE_FRAME_MAX_PAYLOAD) {
        return 0;
    }
    const size_t total = BLE_FRAME_OVERHEAD + len;
    if (cap < total) {
        return 0;
    }

    out[0] = BLE_FRAME_HEAD0;
    out[1] = BLE_FRAME_HEAD1;
    out[2] = BLE_PROTO_VERSION;
    out[3] = cmd;
    out[4] = seq;
    out[5] = (uint8_t)(len & 0xFF);
    out[6] = (uint8_t)(len >> 8);
    if (len > 0 && payload != NULL) {
        memcpy(out + 7, payload, len);
    }

    /* CRC 覆盖"命令字..载荷"（偏移 3 起，长度 4 + len） */
    const uint32_t crc = RES_CRC32_FINAL(res_crc32_update(RES_CRC32_INIT, out + 3, 4 + len));
    wr32(out + 7 + len, crc);
    return total;
}

int ble_frame_parse(const uint8_t *buf, size_t len, ble_frame_t *out)
{
    if (buf == NULL || out == NULL) {
        return -1;
    }
    if (len < BLE_FRAME_OVERHEAD) {
        return 0;
    }
    if (buf[0] != BLE_FRAME_HEAD0 || buf[1] != BLE_FRAME_HEAD1 ||
        buf[2] != BLE_PROTO_VERSION) {
        return -1;
    }

    const uint16_t plen = rd16(buf + 5);
    if (plen > BLE_FRAME_MAX_PAYLOAD) {
        return -1;
    }
    const size_t total = BLE_FRAME_OVERHEAD + plen;
    if (len < total) {
        return 0;
    }

    const uint32_t crc_calc = RES_CRC32_FINAL(res_crc32_update(RES_CRC32_INIT, buf + 3, 4 + plen));
    if (rd32(buf + 7 + plen) != crc_calc) {
        return -1;
    }

    out->version = buf[2];
    out->cmd = buf[3];
    out->seq = buf[4];
    out->payload_len = plen;
    if (plen > 0) {
        memcpy(out->payload, buf + 7, plen);
    }
    return (int)total;
}

int ble_stream_feed(ble_stream_t *s, const uint8_t *data, size_t n, ble_frame_t *out)
{
    if (s == NULL || out == NULL || (data == NULL && n > 0)) {
        return -1;
    }

    /* 缓冲溢出保护：丢弃最旧数据的一半，保持可重同步 */
    if (s->len + n > sizeof(s->buf)) {
        const size_t drop = (s->len + n) - sizeof(s->buf) + sizeof(s->buf) / 2;
        const size_t real_drop = (drop > s->len) ? s->len : drop;
        memmove(s->buf, s->buf + real_drop, s->len - real_drop);
        s->len -= real_drop;
    }
    if (n > 0) {
        memcpy(s->buf + s->len, data, n);
        s->len += n;
    }

    /* 丢弃帧头之前的杂散字节 */
    size_t off = 0;
    while (off < s->len) {
        if (s->buf[off] == BLE_FRAME_HEAD0) {
            if (off + 1 >= s->len || s->buf[off + 1] == BLE_FRAME_HEAD1) {
                break;
            }
        }
        off++;
    }
    if (off > 0) {
        memmove(s->buf, s->buf + off, s->len - off);
        s->len -= off;
    }

    if (s->len < BLE_FRAME_OVERHEAD) {
        return 0;
    }

    const int r = ble_frame_parse(s->buf, s->len, out);
    if (r > 0) {
        memmove(s->buf, s->buf + r, s->len - (size_t)r);
        s->len -= (size_t)r;
        return 1;
    }
    if (r < 0) {
        /* 帧损坏：丢弃首字节重新同步 */
        memmove(s->buf, s->buf + 1, s->len - 1);
        s->len -= 1;
        return -1;
    }
    return 0;
}