# SmartWaterCoaster 安卓上位机

## 当前状态

这是目前手机端使用的 Kotlin 和 Jetpack Compose 工程，保留真实 BLE 和模拟设备两种模式。默认首次启动为模拟模式，连接真实 ESP32 时，请在设备页右上角切换为“真实蓝牙”。

已完成真实联调的内容：扫描设备、BLE 连接、设备信息查询，以及通过 BLE 下发 Wi-Fi 名称和密码，由 ESP32 连接路由器、获取 IP 并回传保存结果。

当前主固件 `firmware/` 已对齐设备名 `SmartCoaster-CAM`、FFF0服务和AA55帧协议，12月10日进展记录确认主固件配网通过。`ble-wifi-0.2.0` 保留为独立的早期联调工程，其烧录文件不得与主固件混用。

当前源码包含提醒间隔、音量、亮度、灯效、夜间模式与城市设置，设备状态/温度/天气展示，以及图片、音频和资源包上传。`ResourcePackageCodec` 已按CUP1格式封装128字节文件头；4张图片和10条语音的实际Kotlin产物通过固件C校验器。2026-12-11已完成完整Android构建与28项单元测试；设置联调和实体Flash资源上传仍需验收，资源包格式通过不等于无线链路通过。

## 安装现有版本

最新安装包：[SmartWaterCoaster-debug.apk](SmartWaterCoaster-debug.apk)，由当前源码构建并通过Debug签名校验，支持Android 8.0及以上。仓库中的安装包已同步为2026-12-11构建版本，本机发布副本为 `build/releases/SmartWaterCoaster-debug-20261211.apk`；本机发布目录同时保存源码哈希清单和28项通过的测试结果。

旧安装包可从Git历史获取。新旧Debug签名不同，装过历史包的手机可能需要先卸载旧版才能安装新版；卸载会清除App本地设置。2026-12-11已在HONOR ANN-AN00上成功安装并启动当前版本，尚未完成真实杯垫联调。

真实连接时开启手机蓝牙并允许相应权限。Wi-Fi 配网使用 2.4GHz 网络；密码只在 App 中填写，不需要写入源码。模拟器可用于界面与模拟模式验证，真实 BLE 联调使用安卓手机。

## 打开与构建

在 Android Studio 中打开本目录，即含有 `settings.gradle.kts` 的 `app/SmartWaterCoaster/`，不要只打开里面的 Android 模块 `app/`。

- JDK 17；Android SDK 34；Build Tools 34.0.0。
- Gradle Wrapper 8.7；Android Gradle Plugin 8.4.2；Kotlin 1.9.24。
- 本机 SDK 路径由 Android Studio 配置到 `local.properties`，该文件不提交。

在本目录执行：

```powershell
.\gradlew.bat assembleDebug
.\gradlew.bat testDebugUnitTest
```

生成的安装包位于 `app/build/outputs/apk/debug/app-debug.apk`。项目原有单元测试保留在 `app/src/test/`，测试日志与历史验收报告不纳入源码目录。

2026-12-11构建检查：先前命令环境因联网限制和依赖缺失而阻塞；后续已通过电脑上的Android Studio下载项目指定依赖，执行 `:app:assembleDebug :app:testDebugUnitTest` 成功，28项测试全部通过。项目声明版本保持不变。详情见 [Android构建验证记录](../../docs/安卓构建验证记录_2026-12-11.md)。

## 代码入口

| 路径 | 职责 |
| --- | --- |
| `app/src/main/java/com/smartwatercoaster/app/feature/` | 设备、设置、配网、资源页面及 ViewModel |
| `app/src/main/java/com/smartwatercoaster/app/core/di/AppContainer.kt` | 组装真实和模拟 BLE、偏好设置及媒体服务 |
| `app/src/main/java/com/smartwatercoaster/app/data/ble/DefaultBleManager.kt` | 请求应答关联和业务操作 |
| `app/src/main/java/com/smartwatercoaster/app/data/ble/RealBleClient.kt` | 扫描、GATT、MTU、通知及读写 |
| `app/src/main/java/com/smartwatercoaster/app/data/ble/BleContracts.kt` | 当前 UUID 和超时参数 |
| `app/src/main/java/com/smartwatercoaster/app/data/ble/BleProtocolCodec.kt` | 二进制帧、CRC 和 JSON 编解码 |

## 当前联调协议

服务为 `FFF0`；控制写入 `FFF1`；数据写入 `FFF2`；通知 `FFF3`。安卓中对应 `0000FFFx-0000-1000-8000-00805F9B34FB`。

应用帧为 `AA 55 | Version 1字节 | MsgType 1字节 | ReqId 2字节 | PayloadLen 2字节 | Payload | CRC16 2字节`。多字节字段为大端，总开销 10 字节；CRC16-CCITT-FALSE 覆盖帧头和载荷。控制载荷使用 UTF-8 JSON。

主固件实现 `get_device_info`、`get_reminder`、`set_reminder`、`set_wifi`、`get_slots`、`upload_start`、`upload_chunk`、`upload_verify`、`upload_commit`、`upload_cancel`；早期独立通信固件仅实现其中设备信息与配网。配网进度使用 `wifi_status` 事件：`accepted`、`connecting`、`connected`、`saved` 或 `failed`；收到 `saved` 才视为本次配网成功。

本目录 `docs/` 保留原有技术设计，其中部分协议与资源规格属于旧草案。遇到 NUS UUID、小端或 11 字节帧头等不同描述时，应核对当前上述源码和双方已确认的协议，不将草案直接当作已实现功能。


## 配套联调固件

已验证的通信固件源码和版本化烧录文件现位于 [firmware/ble_wifi_link](../../firmware/ble_wifi_link/README.md)。该目录与杯垫主固件分别管理，具体适用芯片、地址和校验值见固件说明。
