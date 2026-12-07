# 实施计划与并行分工（Implementation Plan）

> 项目名称：智能提醒喝水杯垫 Android 上位机 APP（SmartWaterCoaster）  
> 构建环境：JDK 17、Android SDK 34、Gradle 8.7（当前无真机/模拟器/ESP32 硬件）

---

## 1. 阶段路线图

```mermaid
flowchart LR
    P1["Phase 1: 架构与契约冻结\n(已完成)"] --> P2["Phase 2: 工程骨架 & Core Models\n(Gradle + 接口 + DI)"]
    P2 --> P3A["Phase 3A: BLE & 协议\n(Real + Fake + BleManager)"]
    P2 --> P3B["Phase 3B: 媒体处理\n(Image + Audio + Player)"]
    P2 --> P3C["Phase 3C: 上传引擎\n(UploadManager 11 状态机)"]
    P2 --> P3D["Phase 3D: UI & ViewModels\n(4 Tab + 主题 + 交互)"]
    P3A --> P4["Phase 4: 集成、单测与 APK 构建\n(Fake BLE 全链路验证)"]
    P3B --> P4
    P3C --> P4
    P3D --> P4
    P4 --> P5["Phase 5: 真实硬件协议对接\n(待固件与原理图文档到达)"]
```

---

## 2. 并行开发分工与文件归属矩阵

为保证多工程师并行开发零冲突，严格按包目录划分写入权限：

| 角色 / 工作流 | 负责目录与核心产出 | 依赖输入 |
|---|---|---|
| **Core & 骨架工程** | `build.gradle.kts`、`settings.gradle.kts`、`AndroidManifest.xml`、`core/common/*`、`core/model/*`、`data/prefs/*`、`di/AppContainer.kt` | `module_interfaces.md` |
| **BLE 与设备协议工程师** | `data/ble/BleProtocolConfig.kt`、`CoasterProtocol.kt`、`BleClient.kt`、`RealBleClient.kt`、`FakeBleClient.kt`、`BleManager.kt`、`BleManagerImpl.kt` | `core/model`, `core/common` |
| **媒体处理工程师** | `media/image/ImageProcessor*.kt`、`media/audio/AudioProcessor*.kt`、`media/audio/AudioPlayer*.kt` | `core/model`, `core/common` |
| **资源传输工程师** | `transfer/UploadManager.kt`、`transfer/UploadManagerImpl.kt` | `core/model`, `data/ble/BleManager` |
| **UI / Compose 工程师** | `ui/theme/*`、`ui/navigation/*`、`ui/components/*`、`ui/device/*`、`ui/settings/*`、`ui/wifi/*`、`ui/resources/*`、`MainActivity.kt` | 所有冻结接口 |

---

## 3. 各模块核心实现要点

### 3.1 Phase 2：工程骨架与冻结契约落地
- 配置单模块 Gradle（Kotlin 1.9.24、Compose BOM、Material 3、Navigation Compose、Coroutines、DataStore Preferences、JUnit 4 + Coroutines Test）。
- 在 `AndroidManifest.xml` 中正确声明 Android 12+（`BLUETOOTH_SCAN` 含 `neverForLocation`、`BLUETOOTH_CONNECT`）与 Android <12（`BLUETOOTH`、`BLUETOOTH_ADMIN`、`ACCESS_FINE_LOCATION`）权限。
- 落地 `core/common`、`core/model` 及全部接口定义，确保编译通过。

### 3.2 Phase 3A：BLE 与协议层
- `CoasterProtocol`：实现二进制帧编解码与标准 `java.util.zip.CRC32` 校验，确保 Wi-Fi 配网帧不打印明文日志。
- `FakeBleClient`：内置模拟杯垫状态（4 图片槽位、10 音频槽位、提醒时长、模拟存储容量、Wi-Fi 配网进度推进），并支持可编程的故障注入（模拟断连、空间不足、校验失败、分包超时）用于测试与演示。
- `RealBleClient`：实现完整的 `BluetoothLeScanner` 扫描、`BluetoothGatt` 连接、MTU 协商、特征值读写与 Notification 回调转 `SharedFlow`。
- `BleManagerImpl`：维护 `connectionState`，实现指令-ACK 匹配、超时控制以及意外断连广播。

### 3.3 Phase 3B：媒体处理层
- `ImageProcessorImpl`：基于 `ContentResolver` 安全加载图片（防 OOM 降采样）、按 `CropRect` 裁剪、缩放到 `ImageSpec.widthPx x heightPx`，支持输出 `RGB565` 字节流（及 `JPEG`/`PNG`）并计算 CRC32。
- `AudioProcessorImpl`：基于 `MediaExtractor` + `MediaCodec` 解码任意常见本地音频为 PCM，按 `TrimRange` 裁剪、混音为单声道并线性重采样至 `AudioSpec.sampleRateHz`，封装标准 44 字节 WAV Header 并计算 CRC32。
- `AudioPlayerImpl`：支持加载本地 `Uri`、按裁剪区间试听、暂停、拖动进度与生命周期释放。

### 3.4 Phase 3C：统一资源传输引擎
- `UploadManagerImpl`：
  - 严格实现 11 状态机迁移与单任务互斥锁。
  - 发送 `UPLOAD_START` 前预校验剩余存储空间。
  - 分包发送遵循 `offset + sequence + taskId`，支持超时重试（最多 `maxChunkRetries` 次）。
  - 订阅 `BleManager.connectionState`，断连即刻失败并释放锁。
  - 仅在 `VERIFY` 与 `COMMIT` 均返回成功 ACK 后进入 `SUCCESS`。

### 3.5 Phase 3D：Compose UI 与 ViewModels
- **视觉规范**：浅蓝白渐变/纯色底（`#F4F8FF`）、主强调蓝（`#2979FF`）、圆角 16dp 白色卡片与柔和阴影。
- **设备页（Device）**：蓝牙状态横幅、模拟模式开关、权限引导、扫描列表、已连接设备信息与存储空间进度条。
- **设置页（Settings）**：自定义 Canvas 圆形表盘选择器 + 15/30/45/60 快捷按钮 + 保存按钮（ACK 前显示加载态，ACK 后刷新数值）。
- **配网页（Wi-Fi）**：2.4GHz 提示卡片、SSID 输入、密码显示/隐藏切换、提交后立即清空密码、配网阶段状态卡片。
- **资源页（Resources）**：顶部“图片（4 槽位）/ 音频（10 槽位）”分段切换，槽位卡片列表、图片裁剪预览弹窗、音频试听与裁剪弹窗、统一上传进度与取消弹窗。

---

## 4. 无硬件环境下的构建与验证策略

在当前无真机、无模拟器、无 ESP32 硬件的环境中，通过以下自动化手段保证交付质量：

1. **编译与打包验证**：
   - 执行 `./gradlew assembleDebug`，确保 Kotlin 编译、Compose 编译、资源合并与 APK 打包零错误。
2. **核心单元测试（`./gradlew testDebugUnitTest`）**：
   - `UploadManagerTest`：覆盖 11 状态机完整成功路径、单任务互斥锁拒绝并发、空间不足失败、分包超时重传成功/超限失败、校验失败、用户取消（`CANCELLING -> CANCELLED`）、传输中 BLE 断连中断、以及“未收到 Commit ACK 绝不报 SUCCESS”断言。
   - `CoasterProtocolTest`：覆盖指令帧/分包帧编解码往返一致性与 CRC32 校验。
   - `WifiSafetyTest`：验证 `WifiProvisionRequest.toString()` 不含明文密码，以及 `WifiViewModel` 提交后立即清空密码状态。
   - `ReminderValidationTest`：验证基于 `DeviceCapabilities` 的时长范围/步进校验及 ACK 前不展示成功状态。
   - `MediaValidationTest`：验证图片尺寸/体积与音频时长/体积的边界校验逻辑。

---

## 5. 后续真机与硬件对接清单（Phase 5 预留）

待获取《原理图v1.1改动说明_资源预算版.docx》及 ESP32 固件 BLE 协议文档后，按以下最小改动面完成真机适配：
1. 更新 `BleProtocolConfig.kt` 中的真实 Service/Characteristic UUID、MTU 及分包大小。
2. 对齐 `CoasterProtocol.kt` 中的指令码、字节序（大端/小端）与校验算法。
3. 核对 `ImageSpec`（分辨率、RGB565 字节序或 JPEG 压缩质量）与 `AudioSpec`（采样率、位深、最大时长）。
4. 在 Android 真机上关闭“模拟 BLE 模式”，连接 ESP32 杯垫完成 F01~F06 端到端实测。
