# 智能提醒喝水杯垫 — BLE 通信协议规范（草案）

> **协议版本**：`v0.1-draft (Provisional — Pending Firmware Sign-off)`  
> **适用范围**：智能提醒喝水杯垫 Android 上位机 APP ↔ ESP32 下位机  
> **文档状态**：草案 / 暂定契约（用于 Phase 1-2 架构设计、Fake BLE 仿真开发与接口解耦；**严禁将标注为 `[PROVISIONAL]` 的参数视为最终固件定版规格**）

---

## 0. 状态标识与契约边界

为避免将仿真/暂定参数误认为已定版的 ESP32 固件规格，本文档严格区分三类信息：

| 标签 | 含义 | 开发约束 |
| :--- | :--- | :--- |
| `[CONFIRMED]` | 来自《智能提醒喝水杯垫_上位机软件设计_修订版.docx》的已确认业务需求 | 作为领域模型与核心用例的稳定边界 |
| `[PROVISIONAL]` | 暂定草案默认值（用于 Fake BLE 闭环开发与单元测试） | **必须集中配置于 `BleProtocolConfig`**，禁止硬编码分散在业务层 |
| `[PENDING]` | 尚未与 ESP32 固件团队确认的关键参数 | 联调前须在 [firmware_interface.md](file:///C:/Users/22513/Desktop/bottle/SmartWaterCoaster/docs/firmware_interface.md) 中逐项签核，并追踪于 [open_questions.md](file:///C:/Users/22513/Desktop/bottle/SmartWaterCoaster/docs/open_questions.md) |

---

## 1. GATT 服务与特征值定义（项 1 & 2）

### 1.1 广播与发现策略 `[PROVISIONAL / PENDING]`

- **广播设备名称前缀**：`SmartCoaster-`（`[PROVISIONAL]`，待固件确认是否支持名称过滤或自定义 Manufacturer Specific Data）
- **广播服务 UUID**：在广播包或 Scan Response 中携带主业务 Service UUID，便于 Android 端使用 `ScanFilter` 过滤目标设备。

### 1.2 GATT Service & Characteristic 表 `[PROVISIONAL / PENDING]`

> **注意**：以下 128-bit UUID 均为 `v0.1-draft` 占位 UUID，将在与 ESP32 固件团队对齐后替换。

| 角色 | 名称 | 暂定 UUID `[PROVISIONAL]` | 属性 (Properties) | 说明 |
| :--- | :--- | :--- | :--- | :--- |
| **Service** | Coaster Primary Service | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` | Primary Service | 主通信服务（参考 NUS 风格的占位 UUID，待固件分配专属 UUID） |
| **Write Char** | Control & Data Write | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` | `WRITE` / `WRITE_NO_RESPONSE` | Android → ESP32 下行控制指令与资源数据块（默认控制帧走 `WRITE`，数据块可选 `WRITE_NO_RESPONSE` `[PENDING]`） |
| **Notify Char** | Response & Event Notify | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` | `NOTIFY` | ESP32 → Android 上行响应、分块 ACK、异步状态通知（需开启 CCCD `0x2902`） |

> **可选扩展 `[PENDING]`**：若固件希望将「控制通道」与「高速数据通道」拆分为两个独立的 Write Characteristic（例如 `CTRL_WRITE` + `DATA_WRITE`），Android 端已在 `BleProtocolConfig` 中预留独立 UUID 字段；当两者配置为同一 UUID 时复用单通道。

### 1.3 MTU 协商 `[PROVISIONAL / PENDING]`

- BLE 默认 ATT MTU 为 `23 bytes`（有效载荷仅 `20 bytes`）。
- 连接建立且服务发现前/后，Android 端主动发起 `requestMtu(preferredMtu)`：
  - **暂定目标 MTU**：`247 bytes`（有效 ATT 载荷 `244 bytes`）`[PROVISIONAL]`
  - **回退策略**：以 `onMtuChanged(mtu)` 回调值为准，动态计算单包最大载荷 `maxAttPayload = negotiatedMtu - 3`。

---

## 2. 帧封装、分包与 ACK 机制（项 6、7、8）

### 2.1 传输层帧封装（Framing）`[PROVISIONAL / PENDING]`

> 当前固件尚未最终确定采用 **纯二进制协议** 还是 **二进制帧头 + JSON 载荷**。`v0.1-draft` 采用**轻量级二进制帧头 + 可配置载荷编码（控制帧 JSON / 数据块 Raw Binary）**，既便于联调抓包排错，也保持对纯二进制编码的平滑替换能力。

#### 统一帧格式（Little-Endian `[PROVISIONAL]`）

```text
+--------+--------+--------+--------+--------+------------+-------------+---------+
| Magic  | Ver    | Flags  | CmdId  | ReqId  | PayloadLen |   Payload   | FrameCRC|
| 2 B    | 1 B    | 1 B    | 1 B    | 2 B    | 2 B        | 0..N B      | 2 B     |
+--------+--------+--------+--------+--------+------------+-------------+---------+
  0xAA55   0x01     bitmask  uint8    uint16   uint16       bytes         CRC16
```

| 字段 | 大小 | 类型 | 说明 `[PROVISIONAL]` |
| :--- | :--- | :--- | :--- |
| `Magic` | 2 bytes | `uint16` | 帧同步头，固定 `0xAA55` |
| `Ver` | 1 byte | `uint8` | 协议版本号，`v0.1-draft` 为 `0x01` |
| `Flags` | 1 byte | `uint8` | 位标志：`bit0`=方向(0:Req, 1:Resp/Notify)，`bit1`=编码(0:JSON, 1:Binary)，`bit2`=分片续包(0:单帧/末帧, 1:还有后续分片) |
| `CmdId` | 1 byte | `uint8` | 指令码（见第 4 节） |
| `ReqId` | 2 bytes | `uint16` | 请求关联 ID（`1..65535` 循环递增；`0` 保留给设备主动异步推送） |
| `PayloadLen` | 2 bytes | `uint16` | `Payload` 字节长度 |
| `Payload` | `0..N` bytes | `byte[]` | 控制指令为 UTF-8 JSON；资源数据块为 Binary 结构 |
| `FrameCRC` | 2 bytes | `uint16` | CRC-16/CCITT-FALSE，覆盖 `Ver..Payload`（不含 `Magic` 和 `FrameCRC`） |

- **帧头+帧尾总开销**：`11 bytes`。
- **单帧超过 ATT MTU 时的链路层拆包**：若单条控制帧总长超过 `negotiatedMtu - 3`，由协议编解码层按 `maxAttPayload` 切片写入，接收端按 `Magic` + `PayloadLen` + `FrameCRC` 重组。

### 2.2 资源分块机制（Chunking）`[PROVISIONAL / PENDING]`

- 资源文件（图片/音频）在业务层切分为固定上限的逻辑数据块（Chunk），通过 `SEND_RESOURCE_CHUNK (0x11)` 依次传输。
- **暂定默认分块大小**：`defaultChunkSize = 200 bytes`（在 `MTU = 247` 时，单块总帧长 `11 + 12(块头) + 200 = 223 bytes ≤ 244 bytes`，可单次 GATT Write 发出，避免二次拆包）`[PROVISIONAL]`。
- **动态协商**：在 `START_RESOURCE_UPLOAD` 响应中，设备可返回 `negotiatedChunkSize`；APP 取 `min(localMaxChunkSize, negotiatedChunkSize)`。

### 2.3 ACK 确认机制 `[PROVISIONAL / PENDING]`

- **暂定默认模式**：**Stop-and-Wait（逐块 ACK）**，即发送 1 个 Chunk 后等待设备返回该 `seq/offset` 的 ACK，再发送下一块。
  - 优点：实现简单、ESP32 RAM 缓冲占用极低、乱序处理成本低。
  - 缺点：吞吐量受 BLE Connection Interval 限制。
- **可选演进 `[PENDING]`**：若固件支持滑动窗口（如 `windowSize = 4` 或 `8`，每 N 块返回一次累计 ACK），可通过 `GET_DEVICE_INFO` 或 `START_RESOURCE_UPLOAD` 响应下发 `windowSize` 字段启用。

---

## 3. 请求/响应信封、`reqId` 匹配与错误码（项 3、4、5）

### 3.1 通用请求/响应信封 `[PROVISIONAL]`

控制类指令（JSON 载荷）统一采用如下信封结构：

**请求 Payload（Android → ESP32）**：
```json
{
  "reqId": 1024,
  "params": { ... }
}
```

**响应 Payload（ESP32 → Android）**：
```json
{
  "reqId": 1024,
  "code": 0,
  "message": "OK",
  "data": { ... }
}
```
> 说明：`reqId` 同时存在于二进制帧头（用于底层快速匹配与二进数据块关联）和 JSON 信封（用于日志可读性，两者值须一致）。

### 3.2 `reqId` 生成与匹配规则 `[CONFIRMED 语义 / PROVISIONAL 实现]`

1. Android 端维护原子递增计数器 `1..65535`（溢出回绕至 `1`，跳过 `0`）。
2. 发送请求前在 `PendingRequestRegistry` 注册 `(reqId, cmdId, deferred, timeoutJob)`。
3. 收到 Notify 响应帧时，按 `(reqId, cmdId)` 精确匹配并完成对应的 `CompletableDeferred`。
4. **异常场景处理**：
   - **超时未响应**：移除注册项，向上抛出 `BleTimeoutException` 或触发重试。
   - **迟到/重复响应**：找不到对应 `reqId` 时记录 Warning 日志并安全丢弃，不影响后续指令。
   - **断连清理**：BLE 链路断开时，立即将所有挂起中的 `PendingRequest` 以 `ERR_DISCONNECTED` 失败结束。

### 3.3 标准化错误码定义 `[PROVISIONAL / PENDING]`

| 错误码区间 | 错误码 | 标识常量 | 含义 | 是否建议自动重试 |
| :--- | :--- | :--- | :--- | :--- |
| **成功** | `0` | `OK` | 操作成功 | - |
| **通用协议错误** | `1001` | `ERR_INVALID_FRAME` | 帧格式错误或 CRC 校验失败 | 是（限次） |
| `1000..1099` | `1002` | `ERR_UNSUPPORTED_CMD` | 不支持的指令码 | 否 |
| | `1003` | `ERR_INVALID_PARAM` | 参数缺失、类型错误或超出允许范围 | 否 |
| | `1004` | `ERR_DEVICE_BUSY` | 设备正忙（如正在执行其他上传或配网） | 是（退避重试） |
| | `1005` | `ERR_INTERNAL` | 固件内部错误 | 视情况 |
| **提醒配置错误** | `2001` | `ERR_REMINDER_OUT_OF_RANGE` | 提醒时长超出设备允许范围或步长不合法 | 否 |
| `2000..2099` | `2002` | `ERR_REMINDER_SAVE_FAILED` | 提醒时长写入 NVS/Flash 失败 | 是（1次） |
| **Wi-Fi 配网错误** | `3001` | `ERR_WIFI_INVALID_SSID` | SSID 为空或超长（>32 bytes） | 否 |
| `3000..3099` | `3002` | `ERR_WIFI_INVALID_PASSWORD` | 密码格式/长度不合法 | 否 |
| | `3003` | `ERR_WIFI_AP_NOT_FOUND` | 未扫描到目标热点（常见于 5GHz 热点或信号过弱） | 否 |
| | `3004` | `ERR_WIFI_AUTH_FAILED` | Wi-Fi 密码错误或认证失败 | 否 |
| | `3005` | `ERR_WIFI_DHCP_TIMEOUT` | 关联成功但获取 IP 超时 | 否（提示用户重试） |
| | `3006` | `ERR_WIFI_SAVE_FAILED` | 联网成功但凭据持久化保存失败 | 否 |
| **资源上传错误** | `4001` | `ERR_INVALID_SLOT` | 目标槽位 `slotId` 不存在或与 `resourceType` 不匹配 | 否 |
| `4000..4099` | `4002` | `ERR_UNSUPPORTED_FORMAT` | 图片/音频编码格式、分辨率、采样率等不符合设备规格 | 否 |
| | `4003` | `ERR_FILE_TOO_LARGE` | 文件体积超过单槽位上限或剩余存储空间不足 | 否 |
| | `4004` | `ERR_UPLOAD_SESSION_INVALID` | `uploadId` 不存在、已过期或已关闭 | 否 |
| | `4005` | `ERR_OFFSET_MISMATCH` | 分块 `offset` 与设备期望偏移量不一致 | 是（按 `expectedOffset` 重发） |
| | `4006` | `ERR_FLASH_WRITE_FAILED` | 分块写入 Flash 失败 | 是（限次） |
| | `4007` | `ERR_CHECKSUM_MISMATCH` | 完整文件校验和（CRC32/SHA256）不匹配 | 否（需重新上传） |
| | `4008` | `ERR_COMMIT_FAILED` | 资源校验通过但原子提交/切换失败 | 否 |
| | `4009` | `ERR_CANCEL_FAILED` | 取消上传或回滚失败 | 否 |
| **上位机本地错误** | `9001` | `ERR_LOCAL_TIMEOUT` | 上位机等待响应超时 | 视指令策略 |
| `9000..9099` | `9002` | `ERR_LOCAL_DISCONNECTED` | BLE 连接已断开 | 否 |
| | `9003` | `ERR_LOCAL_CANCELLED` | 用户主动取消操作 | 否 |

---

## 4. 八大核心业务指令定义（项 11、12、13、14、15、16）

以下 8 条指令均源自设计文档 `[CONFIRMED]`，其 `CmdId` 数值与字段结构为 `v0.1-draft` `[PROVISIONAL]`。

| 序号 | 指令名称 | `CmdId` `[PROVISIONAL]` | 方向 | 对应设计文档能力 |
| :--- | :--- | :--- | :--- | :--- |
| 1 | `GET_DEVICE_INFO` | `0x01` | APP ↔ ESP32 | 获取设备信息（项 16） |
| 2 | `GET_REMINDER_INTERVAL` | `0x02` | APP ↔ ESP32 | 读取提醒时长 |
| 3 | `SET_REMINDER_INTERVAL` | `0x03` | APP ↔ ESP32 | 设置提醒时长（项 15） |
| 4 | `SET_WIFI_CONFIG` | `0x04` | APP ↔ ESP32 | 配置网络 / Wi-Fi（项 14） |
| 5 | `START_RESOURCE_UPLOAD` | `0x10` | APP ↔ ESP32 | 开始资源上传 |
| 6 | `SEND_RESOURCE_CHUNK` | `0x11` | APP ↔ ESP32 | 发送资源数据块 |
| 7 | `FINISH_RESOURCE_UPLOAD` | `0x12` | APP ↔ ESP32 | 完成资源上传与提交切换（项 11、13） |
| 8 | `CANCEL_RESOURCE_UPLOAD` | `0x13` | APP ↔ ESP32 | 取消资源上传（项 12） |

---

### 4.1 `GET_DEVICE_INFO` (`0x01`) — 获取设备信息（项 16）

- **请求 `params`**：`{}`（无参数）
- **响应 `data`**：
```json
{
  "deviceId": "ESP32-COASTER-A1B2C3",
  "firmwareVersion": "0.1.0-dev",
  "protocolVersion": "0.1-draft",
  "storage": {
    "totalBytes": 4194304,
    "freeBytes": 2097152
  },
  "capabilities": {
    "maxMtu": 247,
    "preferredChunkSize": 200,
    "checksumAlgorithm": "CRC32",
    "supports24GHzOnly": true,
    "reminderMinMinutes": 5,
    "reminderMaxMinutes": 180,
    "reminderStepMinutes": 5
  },
  "resourceSpecs": {
    "imageSlotCount": 4,
    "imageSpec": {
      "width": 240,
      "height": 240,
      "format": "RGB565_LE",
      "maxFileSizeBytes": 122880
    },
    "audioSlotCount": 10,
    "audioSpec": {
      "format": "WAV_PCM",
      "sampleRateHz": 16000,
      "channels": 1,
      "bitDepth": 16,
      "maxDurationMs": 5000,
      "maxFileSizeBytes": 163840
    }
  }
}
```
> **设计要点**：若真机固件返回 `resourceSpecs` 与 `capabilities`，Android 端应优先以设备动态下发的参数覆盖本地暂定默认值，实现前向兼容。

---

### 4.2 `GET_REMINDER_INTERVAL` (`0x02`) — 读取提醒时长

- **请求 `params`**：`{}`
- **响应 `data`**：
```json
{
  "minutes": 45,
  "minMinutes": 5,
  "maxMinutes": 180,
  "stepMinutes": 5
}
```
> `[PENDING]`：提醒时长允许范围与步长（如 `5..180` 分钟、步长 `5` 或 `1` 分钟，是否支持 `0` 表示关闭提醒）待与固件确认。

---

### 4.3 `SET_REMINDER_INTERVAL` (`0x03`) — 设置提醒时长（项 15）

- **请求 `params`**：
```json
{
  "minutes": 60
}
```
- **响应 `data`**：
```json
{
  "accepted": true,
  "saved": true,
  "actualMinutes": 60
}
```
- **语义要求 `[CONFIRMED]`**：
  - 设备端须完成参数校验与持久化保存，并在响应中明确返回**校验/保存结果**及**实际生效值 `actualMinutes`**（或错误码 `ERR_REMINDER_OUT_OF_RANGE` / `ERR_REMINDER_SAVE_FAILED`）。
  - Android 端仅在收到 `code == 0 && saved == true` 后才认定保存成功，并以 `actualMinutes` 刷新 UI。

---

### 4.4 `SET_WIFI_CONFIG` (`0x04`) — 配置网络 / Wi-Fi（项 14）

- **请求 `params`**：
```json
{
  "ssid": "HomeWiFi_2.4G",
  "password": "********"
}
```
> **安全要求**：Android 端日志模块必须对 `password` 字段进行脱敏（掩码输出 `***`），禁止明文写入日志或崩溃上报。

- **响应 `data`（三阶段结果明确区分 `[CONFIRMED]`）**：
```json
{
  "acceptResult": "ACCEPTED",
  "connectResult": "CONNECTED",
  "saveResult": "SAVED",
  "ipAddress": "192.168.1.108",
  "rssi": -54
}
```
| 字段 | 可选枚举值 `[PROVISIONAL]` | 说明 |
| :--- | :--- | :--- |
| `acceptResult` | `ACCEPTED`, `REJECTED` | 固件是否受理本次配网参数（SSID/密码合法性） |
| `connectResult` | `PENDING`, `CONNECTED`, `AP_NOT_FOUND`, `AUTH_FAILED`, `DHCP_TIMEOUT`, `FAILED` | ESP32 连接路由器的实际结果 |
| `saveResult` | `NOT_SAVED`, `SAVED`, `SAVE_FAILED` | Wi-Fi 凭据是否成功持久化至 NVS |

> **同步 vs 两阶段异步通知 `[PENDING]`**：由于 ESP32 连接路由器通常耗时 `3 ~ 15 秒`，存在两种交互模式待固件确认：
> 1. **单次长超时响应**（暂定默认）：APP 发送请求后等待最多 `25s`，固件完成联网与保存后一次性返回最终结果。
> 2. **受理+进度/终态异步通知**：固件先立即回 `acceptResult=ACCEPTED, connectResult=PENDING`，联网完成后再通过同 `reqId` 的 Notify 推送最终 `connectResult` 与 `saveResult`。
> Android 端协议层需同时兼容这两种状态机流转。

---

### 4.5 `START_RESOURCE_UPLOAD` (`0x10`) — 开始资源上传

- **请求 `params`**：
```json
{
  "uploadId": "upl-20261206-0001",
  "slotId": 0,
  "resourceType": "IMAGE",
  "fileSize": 115200,
  "checksumAlgorithm": "CRC32",
  "checksum": "A1B2C3D4",
  "metadata": {
    "format": "RGB565_LE",
    "width": 240,
    "height": 240
  }
}
```
  - 当 `resourceType == "AUDIO"` 时，`metadata` 示例：
```json
{
  "format": "WAV_PCM",
  "sampleRateHz": 16000,
  "channels": 1,
  "bitDepth": 16,
  "durationMs": 2400
}
```
- **响应 `data`**：
```json
{
  "uploadId": "upl-20261206-0001",
  "accepted": true,
  "negotiatedChunkSize": 200,
  "windowSize": 1,
  "resumeOffset": 0
}
```
- **拒绝场景**：若槽位非法、空间不足或规格不符，返回 `code != 0`（如 `4001/4002/4003`）及 `accepted: false` 与明确 `message`。

---

### 4.6 `SEND_RESOURCE_CHUNK` (`0x11`) — 发送资源数据块

为减少 Base64 膨胀（33% 额外带宽损耗），数据块帧的 `Flags.bit1 = 1`（Binary 编码）`[PROVISIONAL]`：

- **请求 Binary Payload 布局（Little-Endian）**：
```text
+------------------+------------+------------+------------+------------------+
| uploadIdHash (4B)| seq (2B)   | offset (4B)| dataLen(2B)| rawData (0..N B) |
+------------------+------------+------------+------------+------------------+
```
  - `uploadIdHash`：`uploadId` 字符串的 CRC32（4 bytes），或由固件在 `START_RESOURCE_UPLOAD` 分配的 `uint32 sessionToken` `[PENDING]`。
  - `seq`：`uint16`，从 `0` 开始递增的分块序号。
  - `offset`：`uint32`，本块在完整文件中的字节偏移量。
  - `dataLen`：`uint16`，本块有效数据字节数。
  - `rawData`：原始二进制字节。

- **响应 Payload（ACK）**：
```json
{
  "uploadId": "upl-20261206-0001",
  "seq": 12,
  "receivedOffset": 2400,
  "nextExpectedOffset": 2600
}
```
> 若固件发现 `offset != expectedOffset`，返回 `code = 4005 (ERR_OFFSET_MISMATCH)` 并携带正确的 `nextExpectedOffset`，APP 据此重发对应偏移量的数据块。

---

### 4.7 `FINISH_RESOURCE_UPLOAD` (`0x12`) — 完成资源上传（项 11 & 13）

- **请求 `params`**：
```json
{
  "uploadId": "upl-20261206-0001",
  "totalBytes": 115200,
  "checksumAlgorithm": "CRC32",
  "checksum": "A1B2C3D4"
}
```
- **响应 `data`**：
```json
{
  "uploadId": "upl-20261206-0001",
  "verifyResult": "PASSED",
  "commitResult": "COMMITTED",
  "activeSlotId": 0,
  "resourceType": "IMAGE"
}
```
- **原子提交与切换要求（项 13）`[CONFIRMED 语义 / PENDING 固件实现]`**：
  1. 设备先将分块写入临时缓冲区/Staging 分区。
  2. 收到 `FINISH_RESOURCE_UPLOAD` 后，先执行**完整文件长度与校验和验证**（`verifyResult`）。
  3. 仅当校验通过后，执行**资源提交与槽位指针切换**（`commitResult`），确保新资源生效；若校验或写入失败，原槽位资源保持不变。

---

### 4.8 `CANCEL_RESOURCE_UPLOAD` (`0x13`) — 取消资源上传（项 12）

- **请求 `params`**：
```json
{
  "uploadId": "upl-20261206-0001",
  "reason": "USER_CANCELLED"
}
```
- **响应 `data`**：
```json
{
  "uploadId": "upl-20261206-0001",
  "cancelled": true,
  "rollbackState": "PREVIOUS_RESOURCE_INTACT"
}
```
- **回滚语义 `[PENDING]`**：建议固件在取消或异常中断时丢弃临时区数据，保证目标槽位原有资源完好无损（`PREVIOUS_RESOURCE_INTACT`）。若固件受 Flash 空间限制采用直接覆盖写（无 Staging 区），须在联调前明确告知并在 APP 端增加风险提示。

---

## 5. 可靠性机制：超时、重试、校验与状态时序（项 9、10、11）

### 5.1 超时配置表 `[PROVISIONAL]`

| 操作类型 | 暂定超时时间 | 说明 |
| :--- | :--- | :--- |
| BLE 连接建立 | `10,000 ms` | GATT Connect + Service Discovery + MTU + CCCD |
| 普通控制指令（0x01/0x02/0x03/0x10/0x13） | `5,000 ms` | 单次请求等待响应超时 |
| Wi-Fi 配网指令（0x04） | `25,000 ms` | 包含路由器扫描、认证与 DHCP 耗时 |
| 单个资源分块 ACK（0x11） | `3,000 ms` | 单次 Chunk 写入后等待 ACK 超时 |
| 完成校验与提交（0x12） | `10,000 ms` | 预留 Flash 整包 CRC 计算与提交耗时 |
| 上传会话总无活动超时 | `30,000 ms` | 超过该时间无有效进度，判定传输失败并触发清理 |

### 5.2 重试策略 `[PROVISIONAL]`

| 场景 | 最大重试次数 | 退避间隔 | 处理说明 |
| :--- | :--- | :--- | :--- |
| 普通控制指令超时 / `ERR_INVALID_FRAME` / `ERR_DEVICE_BUSY` | `2 次` | `300 ms`, `600 ms` | 幂等读取/设置可安全重试 |
| 资源分块超时 / `ERR_OFFSET_MISMATCH` / `ERR_FLASH_WRITE_FAILED` | `3 次 / 块` | `200 ms`, `400 ms`, `800 ms` | 携带相同 `offset` 重发；若收到 `nextExpectedOffset` 则对齐后重发 |
| Wi-Fi 配网指令 | `0 次`（不自动重试） | - | 避免密码错误导致路由器锁死或重复耗时，由用户主动发起重试 |
| 参数错误 / 槽位非法 / 空间不足 / 校验和不匹配 | `0 次` | - | 确定性业务失败，立即终止并展示明确错误原因 |

### 5.3 完整文件校验（项 11）`[PROVISIONAL / PENDING]`

- **暂定默认算法**：`CRC32`（IEEE 802.3，输出 8 位大写十六进制字符串，如 `"A1B2C3D4"`）。
- **备选算法**：`SHA256`（64 位大写十六进制字符串），若固件端倾向使用 mbedTLS SHA-256，可通过 `BleProtocolConfig.checksumAlgorithm` 切换。

### 5.4 核心交互时序图

#### 资源上传（正常提交 + 异常取消）

```mermaid
sequenceDiagram
    autonumber
    participant APP as Android APP
    participant ESP as ESP32 固件

    APP->>ESP: START_RESOURCE_UPLOAD (uploadId, slotId, type, size, crc32, meta)
    ESP-->>APP: ACK (accepted=true, negotiatedChunkSize=200)

    loop 按 negotiatedChunkSize 分块发送
        APP->>ESP: SEND_RESOURCE_CHUNK (uploadId, seq, offset, data)
        alt 分块正常接收
            ESP-->>APP: CHUNK_ACK (seq, nextExpectedOffset)
        else 块超时或偏移不匹配
            ESP-->>APP: ERR_OFFSET_MISMATCH (nextExpectedOffset)
            APP->>ESP: 重发 SEND_RESOURCE_CHUNK (对齐 offset)
        end
    end

    alt 用户中途取消
        APP->>ESP: CANCEL_RESOURCE_UPLOAD (uploadId, USER_CANCELLED)
        ESP-->>APP: ACK (cancelled=true, PREVIOUS_RESOURCE_INTACT)
    else 全部数据块发送完成
        APP->>ESP: FINISH_RESOURCE_UPLOAD (uploadId, totalBytes, crc32)
        ESP-->>APP: ACK (verifyResult=PASSED, commitResult=COMMITTED)
    end
```

#### Wi-Fi 配网时序

```mermaid
sequenceDiagram
    autonumber
    participant APP as Android APP
    participant ESP as ESP32 固件
    participant AP as 2.4GHz 路由器

    APP->>ESP: SET_WIFI_CONFIG (ssid, password)
    Note over ESP: 校验参数合法性 (acceptResult)
    ESP->>AP: 扫描、认证并请求 DHCP
    alt 连接成功
        AP-->>ESP: 分配 IP
        Note over ESP: 写入 NVS 持久化 (saveResult=SAVED)
        ESP-->>APP: Resp (ACCEPTED, CONNECTED, SAVED, ip, rssi)
    else 热点未找到 / 密码错误 / 超时
        AP-->>ESP: 连接失败
        ESP-->>APP: Resp (ACCEPTED, AUTH_FAILED/AP_NOT_FOUND, NOT_SAVED)
    end
```

---

## 6. 集中式暂定参数配置表（`BleProtocolConfig`）

Android 代码层**必须**将以下所有暂定参数集中封装于单一配置类 `BleProtocolConfig`，以便在固件定版时实现**单点替换**：

| 配置项 | `v0.1-draft` 暂定默认值 `[PROVISIONAL]` | 关联待确认问题 |
| :--- | :--- | :--- |
| `protocolVersion` | `"0.1-draft"` | Q01 |
| `scanNamePrefix` | `"SmartCoaster-"` | Q02 |
| `serviceUuid` | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` | Q01 |
| `writeCharUuid` | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` | Q01 |
| `dataWriteCharUuid` | 同 `writeCharUuid`（单通道） | Q01 |
| `notifyCharUuid` | `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` | Q01 |
| `preferredMtu` | `247` | Q03 |
| `defaultChunkSize` | `200 bytes` | Q03 |
| `framingMode` | `BINARY_HEADER_JSON_CTRL_BIN_DATA` | Q04 |
| `ackMode` | `STOP_AND_WAIT` (`windowSize = 1`) | Q05 |
| `checksumAlgorithm` | `CRC32` | Q06 |
| `controlTimeoutMs` | `5000 ms` | Q07 |
| `wifiTimeoutMs` | `25000 ms` | Q10 |
| `chunkAckTimeoutMs` | `3000 ms` | Q07 |
| `finishTimeoutMs` | `10000 ms` | Q07 |
| `maxChunkRetries` | `3` | Q07 |
