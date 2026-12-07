# SmartWaterCoaster 安卓上位机

## 当前状态

这是目前手机端使用的 Kotlin 和 Jetpack Compose 工程，保留真实 BLE 和模拟设备两种模式。默认首次启动为模拟模式，连接真实 ESP32 时，请在设备页右上角切换为“真实蓝牙”。

已完成真实联调的内容：扫描设备、BLE 连接、设备信息查询，以及通过 BLE 下发 Wi-Fi 名称和密码，由 ESP32 连接路由器、获取 IP 并回传保存结果。

本次联调对应设备名 `SmartCoaster-CAM`、独立通信固件 `ble-wifi-0.2.0`。该固件与仓库现有 `firmware/` 工程尚未完成合并，不能仅依据固件版本中的“0.2”认定双方已兼容。

提醒设置、图片和音频处理、槽位及上传流程在 App 中已有实现或模拟支持，尚未与上述通信固件完成真实集成。资源格式仍需与仓库根目录 `docs/资源格式与槽位表_v0.1_评审稿.md` 的审核结论统一。

## 安装现有版本

下载本目录的 [SmartWaterCoaster-debug.apk](SmartWaterCoaster-debug.apk)，在 Android 8.0 及以上手机安装。此文件为现有 Debug 安装包，本次上传未重新编译或更换签名。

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

服务为 `FFF0`；控制写入 `FFF1`；预留数据写入 `FFF2`；通知 `FFF3`。安卓中对应 `0000FFFx-0000-1000-8000-00805F9B34FB`。

应用帧为 `AA 55 | Version 1字节 | MsgType 1字节 | ReqId 2字节 | PayloadLen 2字节 | Payload | CRC16 2字节`。多字节字段为大端，总开销 10 字节；CRC16-CCITT-FALSE 覆盖帧头和载荷。控制载荷使用 UTF-8 JSON。

当前真实支持的命令为 `get_device_info` 和 `set_wifi`。配网进度使用 `wifi_status` 事件：`accepted`、`connecting`、`connected`、`saved` 或 `failed`；收到 `saved` 才视为本次配网成功。

本目录 `docs/` 保留原有技术设计，其中部分协议与资源规格属于旧草案。遇到 NUS UUID、小端或 11 字节帧头等不同描述时，应核对当前上述源码和双方已确认的协议，不将草案直接当作已实现功能。


## 配套联调固件

已验证的通信固件源码和版本化烧录文件现位于 [firmware/ble_wifi_link](../../firmware/ble_wifi_link/README.md)。该目录与杯垫主固件分别管理，具体适用芯片、地址和校验值见固件说明。
