# cup_mat_fw — 智能提醒喝水杯垫主固件

当前源码版本为 v0.6.0，目标 ESP32，使用 ESP-IDF 5.4.x。主工程已包含本地提醒、BLE 配网、网络天气、存储、资源上传和三页界面服务。

## 工程与版本

| 工程 | 范围 | 构建方式 |
| --- | --- | --- |
| 本级 `main/`、`components/` | 杯垫主固件，后续开发与整机联调入口 | ESP-IDF 5.4.5 |
| `ble_wifi_link/` | 保留的早期独立 BLE/Wi-Fi 联调工程及已验证烧录包 | ESP-IDF 6.1.1，独立构建 |

主固件已经对齐 App 的 FFF0 服务与 AA55 帧协议。独立通信工程仍保留，不能将它的 bootloader、分区表或应用镜像混入主固件包。

12月10日记录确认过模拟放杯提醒、语音播放、App 配网与实时天气。12月11日当前源码已完成 Espressif Clang 全量构建及8套主机测试；此构建尚未烧录，GCC构建与当前硬件验收仍需执行。详细证据见 [构建验证记录](../docs/构建验证记录_2026-12-11.md)。

## 从主工程构建

在 ESP-IDF 5.4.5 终端运行：

```powershell
cd D:\CupMat\cup_mat\firmware
idf.py build
cd ..
python tools/firmware_release.py --build-dir firmware/build
python tools/auto_verify.py --check-package
```

使用纯英文主工程路径即可，不必同步旧副本。`sdkconfig.defaults` 默认4MB开发板、2MB应用分区、1000Hz系统节拍。正式N8模组使用8MB，切换前修改配置并重新构建；烧录参数由生成包的清单提供。

打包工具先增量构建，再核对构建前后源码及配置，生成 `firmware/build/release/`，其中包含三份镜像、构建配置和 `manifest.json`。清单记录源码哈希、镜像哈希、地址、编译器及实机验证状态。已有输出目录不会被覆盖，可用 `--out` 指定新目录。使用外部构建目录时，将 `--build-dir` 指向对应目录。

Clang是ESP-IDF的实验性工具链；本次用于绕过当前运行环境的GCC启动问题，不代表完成标准GCC与实机验证。普通开发继续使用上面的默认GCC流程。

## 烧录与日志采集

```powershell
python tools/auto_verify.py --flash --port COM6
```

烧录前验证文件和当前源码；使用包内Flash容量、频率、模式及地址。`--check-package`只做离线检查，不打开串口。烧录需要ESP-IDF环境的esptool和pyserial。

脚本会复位、发送调试命令并保存串口日志；它是日志采集器，结束并不表示全部硬件验收通过。开发板DTR/RTS保持低电平，烧录后使用脚本的RTS复位脉冲启动。

正式默认倒计时是45分钟，提醒间隔允许5～180分钟、5分钟步进。调试时可通过编译选项 `-DAPP_DEMO_MODE=1` 使用10秒；已经持久保存的提醒设置优先，因此演示模式不保证所有设备都是10秒。放杯检测默认模拟后端，接好红外后再设置 `APP_CUP_BACKEND_IR=1`。

| 控制台命令 | 操作 |
| --- | --- |
| p / r / t | 模拟放杯 / 取杯 / 切换 |
| s | 查询状态与剩余时间 |
| v | Flash、灯珠、红外、摇杆、温度、音频、屏幕自检 |
| b / c | 试听提示音 / 查询机身温度 |
| n / w / h | 网络状态 / 刷新天气 / 帮助 |

## 模块与待验证项

| 模块 | 当前实现 | 实物待验证 |
| --- | --- | --- |
| control / cup | 三状态、去抖、时间回绕、重复提醒、新时长下轮生效 | 红外识别与有效检测时长 |
| voice / bsp_audio | 外部WAV与内置音效、音量、打断、DAC DMA | 功放、喇叭、外部资源播放 |
| storage | W25Q64 FatFs、56槽位、上传事务、备份恢复；设置优先存NVS | 实体Flash上传、掉电与替换 |
| light | 四种氛围灯效、关闭、提醒闪烁、夜间减亮 | 灯板目视效果 |
| input | ADC分档、去抖、事件队列 | 实物摇杆阈值标定 |
| screen / ui_renderer | 428×142横向逐行渲染，主界面、天气、设置 | 厂家初始化表、点亮、性能 |
| network | BLE配网后的Wi-Fi、SNTP、实时与三天天气、湿度 | 新增字段、重连与异常恢复 |
| bsp_ds18b20 | 温度周期采集、异常重试、超温回差 | 传感器与界面联动 |

屏幕厂家表入口为 `components/common/include/board_lcd_init.h`；当前可用标记为0，初始化返回不支持，不能记为屏幕点亮通过。当前使用自定义渲染器，没有接入LVGL。

电池电压、低电量告警、带进度条的开机自检尚未完整实现。原始STM32版spec与当前ESP32方案存在差异，需求验收前需明确口径。

## 无硬件验证

在仓库根目录执行：

```powershell
python tools/run_host_tests.py --idf <ESP-IDF路径>
python tools/check_android_contract.py
python tools/test_firmware_release.py
```

主机测试覆盖状态机、WAV、BLE帧、温度、灯效、界面、天气及存储。Android契约工具使用本机缓存的Kotlin编译器，仅验证实际CUP1序列化，不能代替Android完整构建或手机联调。各工具路径参数见 `--help`。
