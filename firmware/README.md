# cup_mat_fw —— 智能提醒喝水杯垫 固件

## 固件工程导航

| 工程 | 位置 | 使用场景 |
| --- | --- | --- |
| 杯垫主固件 cup_mat_fw | 当前目录的 `main/`、`components/` | 继续开发杯垫驱动、状态机和本地提醒 |
| BLE 与 Wi-Fi 通信联调 | [ble_wifi_link](ble_wifi_link/README.md) | 使用手机 App 验证真实 BLE 连接与 Wi-Fi 配网 |

通信联调的已验证烧录文件位于 [releases/ble-wifi-0.2.0](ble_wifi_link/releases/ble-wifi-0.2.0/)，包含源码版本校验、烧录地址和二进制校验值。它使用 ESP-IDF v6.1.1，与本级主工程分别构建；两者尚未合并，不应因版本号都含“0.2”而混用文件。

以下原有说明描述本级杯垫主固件；通信工程的范围、构建和烧录方法请查看其独立说明。


ESP-IDF 工程（目标芯片：ESP32，工具链 ESP-IDF v5.4.x）。

**当前进度（2026-12-07 全模块软件实现完成）：**
- 整机闭环：放杯 → 倒计时 → 声光提醒 → 取杯停止（已实机验证）
- 驱动层：SPI 总线、W25Q64、WS2812、红外对射、五向摇杆、音频 DAC、DS18B20、NV3007 屏幕框架（除屏幕外均已实现并含自检）
- 服务层：存储（FatFs + 上传事务 + 设置文件）、语音（外部文件/内置双源、打断）、
  网络（WiFi/SNTP/Open-Meteo 天气）、蓝牙（NimBLE GATT + 帧协议 + 资源上传）、设置生效
- 主机端测试 6 组全部通过（状态机/WAV/存储/天气/BLE 帧/DS18B20）
- 待硬件：屏幕初始化序列（需卖家资料）、各外设实物联调（见 `docs/实机联调清单.md`）

---

## 一、目录结构与设计图映射

```
cup_mat_fw/
├── CMakeLists.txt          # 工程根
├── sdkconfig.defaults      # 默认配置（开发板 4MB Flash、UART0 控制台）
├── main/
│   └── main.c              # 应用入口：装配各层、创建任务、调试控制台
├── components/
│   ├── common/             # 公共类型 + 板级引脚 + 应用参数
│   │   ├── cup_types.h     #   ① 状态/事件/语音槽位枚举
│   │   ├── board_pins.h    #   全部 GPIO 的唯一出处（对照原理图 v1.1）
│   │   └── app_config.h    #   应用参数（倒计时秒数等）
│   ├── cup/                #   ② 放杯检测服务（当前模拟后端，含去抖）
│   ├── control/            #   ③ 核心状态机 + 检测与提醒处理 Task
│   ├── input/              #   ④ 摇杆输入服务（占位）
│   ├── light/              #   ⑤ 灯光服务（已接 WS2812 提醒慢闪）
│   ├── voice/              #   ⑥ 语音服务（占位）
│   ├── screen/             #   ⑦ 界面服务（占位）
│   ├── network/            #   ⑧ 网络服务（占位）
│   ├── storage/            #   ⑨ 存储服务（SPI+W25Q64 已接，FatFs 待做）
│   │
│   ├── bsp_spi_master/     # 驱动层：SPI 共享总线（Flash 用 SPI3_HOST）
│   ├── bsp_w25q64/         # 驱动层：W25Q64 读写/擦除/自检
│   ├── bsp_ws2812/         # 驱动层：WS2812×4（RMT 发送）
│   ├── bsp_ir/             # 驱动层：红外对射（点灯采样+自检）
│   └── bsp_joystick/       # 驱动层：五向摇杆 ADC（单次采样+自检）
└── test/host/
    └── control_logic_test.c  # 状态机主机端单元测试（gcc 直接编译）
```

四层架构落位：应用层 = main + control 任务；服务层 = cup/input/light/voice/screen/network/storage；
驱动层 = bsp_* 组件；运行支撑 = ESP-IDF / FreeRTOS / 日志。

## 二、驱动层责任划分

三条约定的规则：

1. **配置唯一源**：所有 GPIO 编号只出现在 `components/common/include/board_pins.h`，任何模块不得私自定义引脚，改板只改这一处。
2. **驱动不懂业务**：bsp_* 只管芯片级操作（电平/时序/协议），不知道"放杯""提醒"这些概念；灯效、去抖等语义全部在服务层。
3. **服务不碰硬件**：服务层只调用 bsp_* 的接口，不直接操作寄存器/GPIO。

| 驱动 | 配置 | 驱动实现 | 验证 | 上层调用者 |
| ---- | ---- | ---- | ---- | ---- |
| SPI 总线 | `bsp_spi_master`（一次性初始化） | — | 系统日志 | bsp_w25q64（屏幕为下一批，用 SPI2） |
| W25Q64 Flash | `bsp_w25q64_init`（挂总线+JEDEC 探测） | `bsp_w25q64`（读/页写/扇区擦/忙等待） | `bsp_w25q64_selftest`（擦→写→读→比对，控制台 `v`） | storage 服务 |
| WS2812×4 | `bsp_ws2812_init`（RMT 信道） | `bsp_ws2812`（GRB 编码、发送） | `bsp_ws2812_selftest`（红→绿→蓝→白→灭，控制台 `v`） | light 服务 |
| 红外对射 | `bsp_ir_init`（TX/RX 引脚） | `bsp_ir`（点灯 100µs 采样） | `bsp_ir_selftest`（5 秒遮挡统计，`v`） | cup 服务（`APP_CUP_BACKEND_IR=1` 时） |
| 五向摇杆 | `bsp_joystick_init`（ADC1_CH6） | `bsp_joystick`（单次采样，互斥保护） | `bsp_joystick_selftest`（3 秒推杆观察范围，`v`） | input 服务（分档+去抖） |
| DS18B20 / 音频 / 屏幕 | 后续批次，同模式 | | | |

硬件插上后，在串口终端输入 `v` 即可一键触发已注册的全部自检。

## 三、编译与烧录

> 构建请使用纯英文路径的副本 `D:\esp\cup_mat_fw`（中文路径会导致 kconfig/ccache 崩溃）；
> 源码正本在课程目录，由开发时同步。首次还需设置：
> `$env:PYTHONUTF8 = "1"` 与 `$env:CCACHE_DIR = "D:\esp\ccache"`。

```
cd D:\esp\cup_mat_fw
idf.py build
idf.py -p COM6 flash
```

烧录完成后，芯片会停在下载模式（打印 `waiting for download`）——这是这块克隆板 DTR/RTS 极性与标准板相反导致的，
esptool 的 "Hard resetting via RTS pin" 在这里无效。直接用通用串口终端打开（它以 DTR=0/RTS=0 打开并
**自动发送复位脉冲**，芯片随即正常启动）：

```
python "D:\GPTProject\嵌入式课程设计\工具\串口诊断\uart_term.py" COM6 115200
```

不建议用 `idf.py -p COM6 monitor`——它默认的复位策略在这块板上会让芯片"装死"。

## 四、演示操作

串口终端里输入单字符（回车发送）：

| 命令 | 含义 |
| ---- | ---- |
| p | 模拟放杯 |
| r | 模拟取杯 |
| t | 放杯/取杯切换 |
| s | 查询当前状态 |
| v | 外设自检（Flash / 灯珠 / 红外 / 摇杆） |
| h | 帮助 |

也可以按板上的 **BOOT 键**（GPIO0）切换放杯/取杯。

## 五、已实现 / 占位一览

| 模块 | 状态 | 说明 |
| ---- | ---- | ---- |
| 核心状态机 | ✅ 已实现 | 待机/计时中/提醒中，含提前取杯取消、重复放杯忽略、时间回绕 |
| 放杯检测 | ✅ 双后端 | 默认模拟（p/r/BOOT）；红外后端已实现，接好杯托后把 `APP_CUP_BACKEND_IR` 改 1；去抖 30ms |
| SPI 总线 + W25Q64 | ✅ 驱动已实现 | 待接芯片验证（控制台 `v`） |
| WS2812 灯珠 | ✅ 驱动已实现 | 待接灯珠验证（控制台 `v`：红→绿→蓝→白→灭） |
| 灯光服务 | ✅ 已接驱动 | 提醒中 4 灯琥珀色慢闪 |
| 存储服务 | ⚠️ 部分 | 驱动就绪；FatFs、资源槽位表待做 |
| 语音 | ⚠️ 占位 | 只打印播放请求；DAC + FM8002A 待接入 |
| 屏幕/界面 | ⚠️ 占位 | NV3007 + LVGL 待接入（可先做 PC 仿真） |
| 摇杆输入 | ✅ 驱动+服务 | ADC 单次采样、五向分档、80ms 去抖、按键事件日志；阈值待实物标定 |
| 网络 | ⚠️ 占位 | ESP32 内置 Wi-Fi 待接入 |

## 六、参数修改

- 引脚：`components/common/include/board_pins.h`（唯一出处）
- 其余参数：`components/common/include/app_config.h`——倒计时时长、放杯去抖次数、**放杯后端开关 `APP_CUP_BACKEND_IR`**、摇杆分档阈值 `APP_JOY_RAW_*`、按键去抖次数。

## 七、状态机单元测试（不需要硬件）

在工程根目录执行（需要 gcc）：

```
gcc -std=c11 -Wall -Wextra -Werror -I components/common/include -I components/control/include components/control/control_logic.c test/host/control_logic_test.c -o build_host_test && ./build_host_test
```

当前 6 个场景均已通过。

## 八、已知问题与注意事项

1. **中文路径**：构建必须用 `D:\esp\cup_mat_fw` 副本；若在课程目录直接 `idf.py build`，会因 GBK 解码与 ccache 崩溃。
2. **克隆板 DTR/RTS 极性**：串口工具打开时置 DTR=0、RTS=0，并补一个 RTS 复位脉冲（`uart_term.py` 已内置，默认开启）；
   esptool 烧录后芯片会停在下载模式（`waiting for download`），单靠拔插 USB 不一定能复位成功。
3. **Flash 容量**：当前开发板 4MB，`sdkconfig.defaults` 按 4MB 配置；作品正式模组 ESP32-WROOM-32E-N8 为 8MB，回板烧录前改回 8MB。
4. **日志与控制台共用 UART0**：打字时日志可能插进来，极端情况下个别 UTF-8 字符被截断，属正常现象。
5. **WS2812 自检与提醒冲突**：提醒进行中不要跑 `v`（灯效会被自检覆盖），属调试工具的已知限制。
6. **未接摇杆时**：GPIO34 悬空可能有偶发"幽灵按键"日志（一次即止，不刷屏）；接上摇杆即正常。放杯默认仍为模拟后端，不影响演示。

## 九、下一步计划

1. 实物验证两批驱动（W25Q64 / WS2812 / 红外 / 摇杆：`v` 自检 + 阈值标定）；红外接好后把 `APP_CUP_BACKEND_IR` 改 1
2. DS18B20 驱动（bsp_ds18b20）与音频 DAC 驱动（bsp_audio）
3. 屏幕驱动 + LVGL（bsp_lcd，SPI2；可先在 PC 仿真工程开发界面）
4. W25Q64 + FatFs、资源槽位表；与 App 端定稿资源格式与 BLE 指令表
5. Wi-Fi 时间/天气；BLE 资源上传