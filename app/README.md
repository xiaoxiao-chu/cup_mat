# app —— Android 上位机

开发中。职责：设备蓝牙连接与管理、Wi-Fi 配网、提示音/图片资源编辑与上传、设备信息展示。

约定：
- 资源文件格式以 `docs/资源格式与槽位表_v0.1_评审稿.md` 为准（App 端负责裁剪/编码/分块，固件端负责校验/落盘）；
- BLE 指令帧格式与固件端共同维护，定稿后放入 `docs/`。

## 当前 Android 工程

完整项目位于 [SmartWaterCoaster](SmartWaterCoaster/README.md)，现有安装包为 [SmartWaterCoaster-debug.apk](SmartWaterCoaster/SmartWaterCoaster-debug.apk)。使用 Android Studio 打开 `app/SmartWaterCoaster/`。

现已通过真实 BLE 完成设备连接、设备信息读取与 Wi-Fi 配网联调；提醒及资源功能仍需继续与正式固件集成。真实连接前在设备页切换“真实蓝牙”。当前使用的独立联调固件为 `ble-wifi-0.2.0`，不表示仓库现有 `firmware/` 已接入相同协议。

具体构建、协议和当前功能边界见工程内说明；本目录原有资源格式约定继续保留。
