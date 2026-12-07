/*
 * BLE 通信协议定义（对应《上位机软件设计》第七章协议草案）
 *
 * 传输模型：App 为主控方，杯垫为从机（NimBLE）。
 * GATT 服务（16 位自定义 UUID，SIG 未分配区间）：
 *   设备信息服务   0xFFE0：信息（读）        0xFFE1
 *   网络配置服务   0xFFE5：命令（写）        0xFFE6
 *                          结果（通知）      0xFFE7
 *   资源传输服务   0xFFF0：指令（写）        0xFFF1
 *                          应答与进度（通知）0xFFF2
 *
 * 帧格式（全部小端）：
 *   [0xA5][0x5A][版本1][命令1][序号1][长度2][载荷 0~244][CRC32(4)=命令字..载荷]
 *   应答帧：命令字 = 请求命令 | 0x80，载荷首字节为错误码。
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_FRAME_HEAD0          0xA5
#define BLE_FRAME_HEAD1          0x5A
#define BLE_PROTO_VERSION        1
#define BLE_FRAME_MAX_PAYLOAD    244
#define BLE_FRAME_OVERHEAD       11 /* 2 头 + 版本 + 命令 + 序号 + 2 长度 + 4 CRC */

/* 命令字（App -> 固件） */
#define BLE_CMD_GET_DEV_INFO     0x01 /* 无载荷；应答载荷见 ble_service.c */
#define BLE_CMD_CFG_NETWORK      0x02 /* [ssid_len:1][ssid][pass_len:1][pass][city_len:1][city] */
#define BLE_CMD_UPLOAD_BEGIN     0x03 /* [slot:2][total_len:4] */
#define BLE_CMD_UPLOAD_CHUNK     0x04 /* [offset:4][data...] */
#define BLE_CMD_UPLOAD_FINISH    0x05 /* [slot:2] */
#define BLE_CMD_UPLOAD_ABORT     0x06 /* [slot:2] */

/* 通知（固件 -> App） */
#define BLE_CMD_PROGRESS_NTF     0x07 /* [offset:4][total:4]：已接收进度 */
#define BLE_CMD_RESP_FLAG        0x80 /* 应答帧标志：cmd | 0x80 */

/* 协议错误码（资源规范第 8 节 + BLE 层补充） */
#define BLE_EC_OK                0x00
#define BLE_EC_SLOT_INVALID      0x01
#define BLE_EC_TOO_LARGE         0x02
#define BLE_EC_NO_SPACE          0x03
#define BLE_EC_WRITE_FAIL        0x04
#define BLE_EC_CRC_FAIL          0x05
#define BLE_EC_BAD_HEADER        0x06
#define BLE_EC_BUSY              0x07
#define BLE_EC_BAD_FRAME         0x10
#define BLE_EC_NOT_CONNECTED     0x12

/* 设备信息应答载荷布局：MAC(6) | 固件主版本(1) | 次版本(1) | 槽位表版本(1) | 剩余空间(4) */
#define BLE_DEV_INFO_PAYLOAD_LEN 13

#ifdef __cplusplus
}
#endif