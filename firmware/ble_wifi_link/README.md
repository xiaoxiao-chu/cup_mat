# BLE 与 Wi-Fi 通信联调固件

## 用途与版本

本工程对应 2026 年 12 月 6 日已烧入 ESP32 并通过手机实测的 **ble-wifi-0.2.0**。

它是独立 ESP-IDF 工程，与上一级杯垫主固件分别构建：

| 工程 | 入口目录 | 主要用途 | ESP-IDF |
| --- | --- | --- | --- |
| 杯垫主固件 cup_mat_fw | `firmware/` | 杯垫状态机、驱动、提示音及正式硬件集成 | 原工程的 v5.4.x |
| 通信联调 coaster_ble_link | `firmware/ble_wifi_link/` | 手机真实 BLE 连接、设备信息与 Wi-Fi 配网 | v6.1.1 |

两者都有“0.2”字样，但不是同一份程序。本工程尚未合入杯垫主固件，不会驱动摄像头、屏幕、灯带、音频或放杯检测，不包含温度识别。

## 已验证的功能

- 广播名称 `SmartCoaster-CAM`，手机可扫描并建立真实 BLE 连接。
- `get_device_info` 返回设备信息与网络快照，App 显示版本 `ble-wifi-0.2.0`。
- `set_wifi` 接收手机提供的网络信息，连接 2.4GHz 路由器并通过 DHCP 获取 IP。
- 成功后在 NVS 保存网络配置，并通过 BLE 返回 `connected`、`saved` 等事件。
- Wi-Fi 配网结束后仍可通过 BLE 查询设备信息。

代码包含重启读取配置的逻辑，但本轮尚未进行断电重启、错误密码及路由器掉线等异常分支的实机测试。运行中掉线尚无持续后台自动重连；App 取消等待也不会自动取消 ESP32 任务。

## 目录管理

```text
ble_wifi_link/
  CMakeLists.txt                 独立工程入口
  sdkconfig.defaults            4MB ESP32 蓝牙与分区默认配置
  partitions.csv                分区布局
  dependencies.lock             已使用的依赖版本锁
  main/
    main.c                      BLE 服务、协议解析与通知队列
    wifi_provision.c            Wi-Fi 任务、驱动事件与 NVS 保存
    wifi_provision.h            配网模块接口
    CMakeLists.txt              组件依赖
    idf_component.yml           cJSON 1.7.19 依赖声明
  releases/
    ble-wifi-0.2.0/              与已烧录版本相同的发布文件
      bootloader.bin
      partition-table.bin
      coaster_ble_link.bin
      flash_args                烧录参数与偏移地址
      SHA256SUMS                三个二进制文件的校验值
      manifest.json             芯片、版本、大小和源码校验值
```

源码后续可继续演进，`releases/<版本号>/` 保存对应版本的固定烧录文件。新版本另建目录，不用新文件覆盖旧版本；临时测试、串口日志、环境安装包、整片 Flash 备份及 Wi-Fi 凭据不放入发布目录。

## 直接烧录已验证版本

适用对象是当前使用的经典 **ESP32、4MB Flash** 开发平台，编译目标为 `esp32`，不是 `esp32s3`。请先确认接线和供电，并备份目标板上需要保留的程序。

打开 ESP-IDF v6.1.1 终端，在本工程的 `releases/ble-wifi-0.2.0/` 目录执行：

```powershell
# 将 COM4 改成目标板实际的串口编号。
python -m esptool --chip esp32 --port COM4 --baud 460800 write-flash '@flash_args'
```

此命令按下表写入引导程序、分区表和应用，不执行整片 Flash 擦除。目标板当前应用会被替换；本烧录包不含 NVS 数据镜像，也不携带任何网络名称或密码。

| 地址 | 文件 | 作用 |
| --- | --- | --- |
| `0x1000` | `bootloader.bin` | 引导程序 |
| `0x8000` | `partition-table.bin` | 分区表 |
| `0x10000` | `coaster_ble_link.bin` | 应用程序 |

使用 DIO、40MHz、4MB 参数。NVS 仍位于 `0x9000`，大小 `0x6000`；PHY 位于 `0xf000`，大小 `0x1000`；应用分区起点 `0x10000`，大小 `0x200000`。不应把应用文件直接烧到地址 0。

可执行 `Get-FileHash .\*.bin -Algorithm SHA256`，与 `SHA256SUMS` 或 `manifest.json` 核对。下载后若文件不完整或校验不一致，先排查下载文件。

## 从源码构建

使用 ESP-IDF **v6.1.1**，进入本独立工程目录；依赖管理器按 `idf_component.yml` 和 `dependencies.lock` 获取 `espressif/cjson` **1.7.19**。不复制本机 SDK、Python 虚拟环境或 `managed_components`。

下面以仓库外目录保存构建产物和生成配置：

```powershell
# 先进入 firmware/ble_wifi_link，再使用对应 IDF 终端执行。
idf.py -B D:/huanjing/qianrushi/builds/ble_wifi_link -DSDKCONFIG=D:/huanjing/qianrushi/builds/ble_wifi_link/sdkconfig -DIDF_TARGET=esp32 build
```

自行构建的文件留在该构建目录，确认版本和校验后再整理成新的发布包，不覆盖本目录提供的已验证文件。串口监视器为 UART0、115200 波特率。

## 手机联调

使用 [Android 上位机工程](../../app/SmartWaterCoaster/README.md) 中的 App。在设备页切换“真实蓝牙”，连接 `SmartCoaster-CAM`，确认版本为 `ble-wifi-0.2.0`，再在配网页输入 2.4GHz 网络名称和密码。

“已接受”只表示请求进入队列；`connected` 表示获取 IP，`saved` 表示配置已提交。手机出现成功提示后，可刷新设备信息核对网络状态。密码无需写进源码、文档或串口日志。

## 当前通信约定

| 项目 | 约定 |
| --- | --- |
| 服务与特征 | `FFF0` 服务，`FFF1` 控制写入，`FFF2` 预留数据写入，`FFF3` 通知 |
| 帧 | `AA 55`、版本、消息类型、2 字节请求编号、2 字节载荷长度、载荷、2 字节 CRC |
| 编码 | 多字节字段大端，JSON 为 UTF-8，总开销 10 字节 |
| 校验 | CRC16-CCITT-FALSE，覆盖帧头及载荷 |
| 指令 | 本版实现 `get_device_info`、`set_wifi` |
| 配网进度 | `wifi_status` 事件，阶段为 `accepted`、`connecting`、`connected`、`saved`、`failed` |

NVS 使用独立命名空间 `coaster_wifi`、键 `station`。当前未启用 NVS 加密或要求 BLE 绑定加密；CRC 只做完整性校验。后续正式产品应继续完善配网取消、掉线重连和凭据保护。

提醒时长、图片音频槽位及资源上传尚未接入该通信固件。合入杯垫主工程时，应将配网服务和 BLE 协议层与本地杯垫控制模块对接，不直接用本工程替换主工程的驱动和状态机。
