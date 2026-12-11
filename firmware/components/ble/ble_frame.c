/*
 * BLE 帧编解码、流式重组与数据块解析（纯逻辑实现）
 *
 * CRC16-CCITT-FALSE：初值 0xFFFF，多项式 0x1021，覆盖从魔数开始的全部字节。
 */
#include "ble_frame.h"

#include <string.h>

uint16_t ble_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static uint16_t rd16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t rd32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

size_t ble_frame_encode(uint8_t *out, size_t cap, uint8_t type, uint16_t req_id,
                        const void *payload, uint16_t len)
{
    if (out == NULL || len > BLE_FRAME_MAX_PAYLOAD) {
        return 0;
    }
    const size_t total = BLE_FRAME_OVERHEAD + len;
    if (cap < total) {
        return 0;
    }
    if (len > 0 && payload == NULL) {
        return 0;
    }

    out[0] = BLE_FRAME_MAGIC0;
    out[1] = BLE_FRAME_MAGIC1;
    out[2] = BLE_PROTO_VERSION;
    out[3] = type;
    out[4] = (uint8_t)(req_id >> 8);
    out[5] = (uint8_t)(req_id & 0xFF);
    out[6] = (uint8_t)(len >> 8);
    out[7] = (uint8_t)(len & 0xFF);
    if (len > 0) {
        memcpy(out + 8, payload, len);
    }
    const uint16_t crc = ble_crc16(out, 8 + (size_t)len);
    out[8 + len] = (uint8_t)(crc >> 8);
    out[9 + len] = (uint8_t)(crc & 0xFF);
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
    if (buf[0] != BLE_FRAME_MAGIC0 || buf[1] != BLE_FRAME_MAGIC1 ||
        buf[2] != BLE_PROTO_VERSION) {
        return -1;
    }

    const uint16_t plen = rd16be(buf + 6);
    if (plen > BLE_FRAME_MAX_PAYLOAD) {
        return -1;
    }
    const size_t total = BLE_FRAME_OVERHEAD + plen;
    if (len < total) {
        return 0;
    }
    if (rd16be(buf + 8 + plen) != ble_crc16(buf, 8 + (size_t)plen)) {
        return -1;
    }

    out->type = buf[3];
    out->req_id = rd16be(buf + 4);
    out->payload_len = plen;
    if (plen > 0) {
        memcpy(out->payload, buf + 8, plen);
    }
    return (int)total;
}

int ble_stream_feed(ble_stream_t *s, const uint8_t *data, size_t n, ble_frame_t *out)
{
    if (s == NULL || out == NULL || (data == NULL && n > 0)) {
        return -1;
    }

    if (n > sizeof(s->buf)) { s->len = 0; return -1; }
    /* 缓冲溢出保护：丢弃一半最旧数据，保留重新同步机会 */
    if (s->len + n > sizeof(s->buf)) {
        const size_t over = s->len + n - sizeof(s->buf);
        const size_t drop = (over + sizeof(s->buf) / 2 > s->len) ? s->len
                                                                 : over + sizeof(s->buf) / 2;
        memmove(s->buf, s->buf + drop, s->len - drop);
        s->len -= drop;
    }
    if (n > 0) {
        memcpy(s->buf + s->len, data, n);
        s->len += n;
    }

    /* 定位帧头（0xAA 0x55） */
    size_t off = 0;
    while (off < s->len) {
        if (s->buf[off] == BLE_FRAME_MAGIC0) {
            if (off + 1 >= s->len || s->buf[off + 1] == BLE_FRAME_MAGIC1) {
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
        memmove(s->buf, s->buf + 1, s->len - 1);
        s->len -= 1;
        return -1;
    }
    return 0;
}

esp_err_t ble_frame_parse_data_chunk(const ble_frame_t *f, ble_data_chunk_t *out)
{
    if (f == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (f->type != BLE_TYPE_DATA_CHUNK || f->payload_len < 1 + 10) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    const uint8_t id_len = f->payload[0];
    if (id_len == 0 || id_len > 32) {
        return ESP_ERR_INVALID_SIZE;
    }
    const size_t head_end = 1u + id_len + 10u;
    if (head_end > f->payload_len) {
        return ESP_ERR_INVALID_SIZE;
    }

    const uint8_t *meta = f->payload + 1 + id_len;
    const uint16_t data_len = rd16be(meta + 8);
    if (head_end + data_len != f->payload_len) {
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(out->task_id, f->payload + 1, id_len);
    out->task_id[id_len] = '\0';
    out->sequence = rd32be(meta);
    out->offset = rd32be(meta + 4);
    out->data_len = data_len;
    out->data = f->payload + head_end;
    return ESP_OK;
}