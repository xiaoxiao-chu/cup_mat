/*
 * BLE 通信协议定义（v0.1，与 Android App 的 BleProtocolCodec.kt 字节级对齐）
 *
 * 该协议由上位机工程（app/SmartWaterCoaster）定义并已通过 ble_wifi_link 联调固件
 * 真机验证，主固件自此对齐同一协议（2026-12-10 对齐改造）。
 *
 * 帧结构（多字节字段一律大端）：
 *   [0..1]  魔数     0xAA 0x55
 *   [2]     版本     0x01
 *   [3]     帧类型   1=请求 2=响应 3=事件 4=数据块 5=数据应答
 *   [4..5]  请求编号
 *   [6..7]  载荷长度 N
 *   [8..8+N) 载荷：UTF-8 JSON（控制类）或二进制（数据块）
 *   [末2字节] CRC16-CCITT（初值 0xFFFF 多项式 0x1021，覆盖 0..7+N，即含帧头）
 *
 * GATT：服务 0xFFF0；0xFFF1 控制写入；0xFFF2 数据写入；0xFFF3 通知。
 * 广播名：SmartCoaster-CAM；广播携带 0xFFF0 UUID。
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_FRAME_MAGIC0      0xAA
#define BLE_FRAME_MAGIC1      0x55
#define BLE_PROTO_VERSION     0x01
#define BLE_FRAME_OVERHEAD    10 /* 8 字节头 + 2 字节 CRC */

#define BLE_TYPE_CMD_REQ      0x01
#define BLE_TYPE_CMD_RESP     0x02
#define BLE_TYPE_EVENT        0x03
#define BLE_TYPE_DATA_CHUNK   0x04
#define BLE_TYPE_DATA_ACK     0x05

/* 载荷上限：出站 device_info 响应约 800 字节 JSON */
#define BLE_FRAME_MAX_PAYLOAD 2048

/* GATT UUID（16 位自定义） */
#define BLE_SERVICE_UUID      0xFFF0
#define BLE_CHR_CONTROL_UUID  0xFFF1
#define BLE_CHR_DATA_UUID     0xFFF2
#define BLE_CHR_NOTIFY_UUID   0xFFF3

/* 设备标识 */
#define BLE_DEVICE_NAME       "SmartCoaster-CAM"

/* 协议错误码（与 App BleProtocolCodec 一致） */
#define BLE_ERR_OK                   0
#define BLE_ERR_INVALID_PARAM        1001
#define BLE_ERR_INSUFFICIENT_STORAGE 1002
#define BLE_ERR_VERIFICATION_FAILED  1003
#define BLE_ERR_TRANSFER_BUSY        1004
#define BLE_ERR_TASK_NOT_FOUND       1005
#define BLE_ERR_SLOT_INVALID         1006
#define BLE_ERR_WIFI_FAILED          1007
#define BLE_ERR_DEVICE_REJECTED      1008

/* 分块协商默认值（App capabilities.maxChunkBytes 默认 180） */
#define BLE_DEFAULT_CHUNK_BYTES      180
#define BLE_PREFERRED_MTU            247

#ifdef __cplusplus
}
#endif