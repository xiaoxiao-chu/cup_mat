# 系统架构设计文档（Architecture）

> 项目名称：智能提醒喝水杯垫 Android 上位机 APP（SmartWaterCoaster）  
> 包名：`com.smartwatercoaster.app`  
> 架构风格：单模块分层架构（UI + ViewModel + Domain/Engine + Data/BLE），轻量手动依赖注入

---

## 1. 架构设计原则

1. **简洁可维护**：采用单 Gradle 模块（`:app`），不引入 Room、Hilt/Dagger 或过度抽象的 Clean Architecture 样板代码；通过 `AppContainer` 单例容器集中装配依赖。
2. **契约先行，协议隔离**：UI 与业务层仅依赖冻结的 `BleManager`、`UploadManager`、`ImageProcessor`、`AudioProcessor`、`AudioPlayer` 接口；硬件未定型的 UUID、帧格式、默认规格全部收敛在 `data/ble` 与 `DeviceInfo` 配置中。
3. **真机与模拟无缝切换**：在 `BleClient` 层提供 `RealBleClient`（Android BLE GATT）与 `FakeBleClient`（全流程模拟与故障注入），通过 `AppPreferences` 开关一键切换，上层 ViewModel 与 `UploadManager` 完全无感知。
4. **单向数据流（UDF）**：所有页面状态通过 `StateFlow<UiState>` 暴露给 Jetpack Compose，用户意图通过 ViewModel 方法触发，副作用（Toast/Snackbar/导航）通过一次性事件流处理。
5. **安全与可靠性优先**：
   - 资源上传强制通过单一 `UploadManager` 状态机并加互斥锁。
   - 设备配置保存与资源上传均严格遵循 **ACK-Driven**（未收到设备确认绝不报成功）。
   - Wi-Fi 密码严禁打日志、严禁持久化、提交后立即清空。

---

## 2. 技术栈选型

| 层次 | 技术选型 | 说明 |
|---|---|---|
| 语言 | Kotlin 1.9.24 | Coroutines + StateFlow/SharedFlow |
| UI 框架 | Jetpack Compose + Material 3 | 声明式 UI、自定义圆形表盘与裁剪交互 |
| 导航 | Navigation Compose | 底部 4 Tab 路由管理 |
| 状态管理 | AndroidX ViewModel + StateFlow | 生命周期感知，配置变更状态保持 |
| BLE 通信 | Android BLE GATT API (`BluetoothManager`, `BluetoothGatt`) | 封装在 `RealBleClient`，兼容 Android 12+ 权限 |
| 文件选择 | `ActivityResultContracts.OpenDocument` / `GetContent` | 系统原生图片与音频选择器 |
| 图片处理 | Android `Bitmap` / `BitmapFactory` / `Canvas` | 裁剪、缩放、RGB565/JPEG/PNG 编码 |
| 音频处理 | `MediaExtractor` + `MediaCodec` + `AudioTrack` + PCM WAV 编码器 | 本地音频解码、裁剪、重采样/转 WAV 及试听播放 |
| 本地偏好 | Jetpack DataStore Preferences | 仅保存模拟模式开关、上次连接设备 ID/名称 |

---

## 3. 分层架构图

```mermaid
flowchart TD
    subgraph UI["Presentation Layer (Jetpack Compose + ViewModel)"]
        D["DeviceScreen & DeviceViewModel"]
        S["SettingsScreen & SettingsViewModel"]
        W["WifiScreen & WifiViewModel"]
        R["ResourcesScreen & ResourcesViewModel"]
    end

    subgraph Engine["Domain / Processing Layer"]
        UM["UploadManager (11-State Machine + Single Task Lock)"]
        IP["ImageProcessor (Crop / Scale / Encode)"]
        AP["AudioProcessor (Trim / Convert PCM WAV)"]
        PL["AudioPlayer (Preview Playback)"]
    end

    subgraph Data["Data & Protocol Layer"]
        BM["BleManager (High-Level Device Operations)"]
        CP["CoasterProtocol (Frame Codec / CRC)"]
        BC["BleClient Interface"]
        RBC["RealBleClient (Android GATT)"]
        FBC["FakeBleClient (Simulator & Fault Injection)"]
        PREF["AppPreferences (DataStore)"]
    end

    subgraph Core["Core Layer"]
        MOD["core/model (Frozen Data Classes & Enums)"]
        ERR["AppResult & AppError"]
    end

    D --> BM
    D --> PREF
    S --> BM
    W --> BM
    R --> BM
    R --> UM
    R --> IP
    R --> AP
    R --> PL

    UM --> BM
    BM --> CP
    BM --> BC
    BC --> RBC
    BC --> FBC

    UI --> Core
    Engine --> Core
    Data --> Core
```

---

## 4. 包结构规划（`com.smartwatercoaster.app`）

```text
app/src/main/java/com/smartwatercoaster/app/
├── SmartWaterCoasterApp.kt          # Application 入口，初始化 AppContainer
├── MainActivity.kt                  # Compose 宿主、底部 4 Tab 导航与全局连接态提示
├── di/
│   └── AppContainer.kt              # 手动依赖注入容器（切换 Real/Fake BLE）
├── core/
│   ├── common/
│   │   ├── AppError.kt              # 统一错误密封类
│   │   ├── AppResult.kt             # Success / Error 结果封装
│   │   └── DispatchersProvider.kt   # 协程调度器抽象（便于单元测试）
│   └── model/
│       ├── BleModels.kt             # BleDevice, ConnectionState
│       ├── DeviceModels.kt          # DeviceInfo, DeviceCapabilities, ImageSpec, AudioSpec
│       ├── ReminderModels.kt        # ReminderConfig
│       ├── WifiModels.kt            # WifiProvisionRequest, WifiProvisionState
│       ├── ResourceModels.kt        # ResourceType, ImageSlotType, SlotStatus, ImageSlotInfo, AudioSlotInfo
│       └── UploadModels.kt          # UploadState(11 states), UploadProgress, UploadTaskRequest
├── data/
│   ├── prefs/
│   │   └── AppPreferences.kt        # DataStore 轻量偏好存储
│   └── ble/
│       ├── BleProtocolConfig.kt     # 临时可配置 UUID / MTU / 超时 / 默认硬件参数
│       ├── CoasterProtocol.kt       # 二进制帧封包/解包与 CRC32 校验
│       ├── BleClient.kt             # 底层 BLE 传输接口
│       ├── RealBleClient.kt         # Android BLE GATT 实现
│       ├── FakeBleClient.kt         # 模拟杯垫实现（支持异常场景注入）
│       ├── BleManager.kt            # 业务层 BLE 管理器接口
│       └── BleManagerImpl.kt        # 业务指令编排、断连监听与超时重试
├── media/
│   ├── image/
│   │   ├── ImageProcessor.kt        # 图片处理接口与模型
│   │   └── ImageProcessorImpl.kt    # Bitmap 裁剪、缩放、RGB565/PNG/JPEG 编码
│   └── audio/
│       ├── AudioProcessor.kt        # 音频处理接口与模型
│       ├── AudioProcessorImpl.kt    # MediaExtractor/MediaCodec 解码、裁剪、WAV 编码
│       ├── AudioPlayer.kt           # 音频试听接口
│       └── AudioPlayerImpl.kt       # MediaPlayer/AudioTrack 试听实现
├── transfer/
│   ├── UploadManager.kt             # 统一上传管理器接口
│   └── UploadManagerImpl.kt         # 11 状态机、单任务互斥锁、分包与重试实现
└── ui/
    ├── theme/                       # Color, Theme, Type（浅蓝白卡片风格）
    ├── navigation/                  # BottomNavItem, AppNavHost
    ├── components/                  # 通用卡片、状态徽章、上传进度弹窗、权限引导弹窗
    ├── device/                      # DeviceScreen, DeviceViewModel
    ├── settings/                    # SettingsScreen, SettingsViewModel, CircularDial
    ├── wifi/                        # WifiScreen, WifiViewModel
    └── resources/                   # ResourcesScreen, ResourcesViewModel, ImageEditorDialog, AudioEditorDialog
```

---

## 5. 关键状态机与数据流设计

### 5.1 统一资源上传 11 状态机（`UploadManager`）

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> PREPARING: "startUpload()"
    PREPARING --> READY: "校验通过 & 构建分包"
    PREPARING --> FAILED: "文件/容量/格式校验失败"

    READY --> REQUESTING: "发送 UPLOAD_START 请求"
    REQUESTING --> TRANSFERRING: "收到设备 ACCEPT ACK"
    REQUESTING --> FAILED: "设备拒绝 / 空间不足 / 超时 / 断连"

    TRANSFERRING --> VERIFYING: "全部分包发送且收到分包 ACK"
    TRANSFERRING --> FAILED: "重传超限 / 断连 / 设备报错"

    VERIFYING --> COMMITTING: "收到设备 CRC 校验通过 ACK"
    VERIFYING --> FAILED: "校验失败 / 超时 / 断连"

    COMMITTING --> SUCCESS: "收到设备落盘 COMMIT ACK"
    COMMITTING --> FAILED: "落盘失败 / 超时 / 断连"

    PREPARING --> CANCELLING: "cancelUpload()"
    READY --> CANCELLING: "cancelUpload()"
    REQUESTING --> CANCELLING: "cancelUpload()"
    TRANSFERRING --> CANCELLING: "cancelUpload()"
    VERIFYING --> CANCELLING: "cancelUpload()"
    CANCELLING --> CANCELLED: "通知设备取消并清理完成"

    SUCCESS --> IDLE: "resetState()"
    FAILED --> IDLE: "resetState()"
    CANCELLED --> IDLE: "resetState()"
```

**关键保护机制**：
- **单任务锁**：`UploadManagerImpl` 内部使用 `Mutex` 或原子状态检查，仅允许从 `IDLE` / 终态（`SUCCESS`/`FAILED`/`CANCELLED`）启动新任务；活跃态下调用 `startUpload()` 直接返回 `AppError.TransferBusy`。
- **断连联动**：`UploadManagerImpl` 订阅 `BleManager.connectionState`，一旦在活跃上传阶段收到 `Disconnected` 或 `ConnectionLost`，立即中止当前协程并转入 `FAILED(AppError.BleDisconnected)`。
- **ACK 强一致**：只有 `COMMITTING` 阶段收到设备明确 `COMMIT_OK` ACK 后，才迁移至 `SUCCESS`。

### 5.2 BLE 连接与业务协作流程

```mermaid
sequenceDiagram
    participant UI as Compose UI
    participant VM as ViewModel
    participant BM as BleManager
    participant BC as BleClient (Real/Fake)

    UI->>VM: 点击连接设备
    VM->>BM: connect(deviceId)
    BM->>BC: connectGatt(deviceId)
    BC-->>BM: Connected (MTU Negotiated)
    BM->>BC: 请求 DeviceInfo & Capabilities
    BC-->>BM: 返回 DeviceInfo
    BM-->>VM: connectionState = Connected(deviceInfo)
    VM-->>UI: 展示已连接状态、存储空间与规格

    Note over BM,BC: 若发生意外断连
    BC-->>BM: Disconnected(unexpected=true)
    BM-->>VM: connectionState = Disconnected(reason)
    BM-->>UI: 全局提示已断开连接，禁用写入按钮
```

---

## 6. 权限与安全架构设计

### 6.1 蓝牙运行时权限兼容策略
- **Android 12+（`Build.VERSION.SDK_INT >= 31`）**：
  - 申请 `Manifest.permission.BLUETOOTH_SCAN`（在 `AndroidManifest.xml` 中配置 `android:usesPermissionFlags="neverForLocation"`）和 `Manifest.permission.BLUETOOTH_CONNECT`。
  - 无需定位权限。
- **Android 8.0 ~ 11（API 26 ~ 30）**：
  - 申请 `Manifest.permission.ACCESS_FINE_LOCATION`，并在扫描前提示用户开启系统位置服务（部分厂商限制）。
- **权限封装**：在 UI 层提供统一的 `BluetoothPermissionGate` 组件，按系统版本动态返回所需权限数组，被拒绝时展示明确解释及跳转系统设置入口。

### 6.2 Wi-Fi 配网安全红线
1. `WifiProvisionRequest` 覆写 `toString()`，强制掩码密码字段（如 `password="***"`），从语言层杜绝意外日志泄露。
2. `WifiViewModel` 在调用 `BleManager.provisionWifi(...)` 发起请求后，立即将 `uiState` 中的 `passwordInput` 置空（`""`）。
3. `CoasterProtocol` 与 `BleClient` 的调试日志仅记录指令类型与长度，严禁打印 Wi-Fi 配网帧的明文 Payload。
4. `AppPreferences` 中不定义任何与 Wi-Fi 凭证相关的 Key。
