# 智能提醒喝水杯垫（Cup Mat）

嵌入式课程设计作品：水杯放上杯垫后自动开始倒计时，到时以语音与灯光提醒喝水；
支持通过手机 App 自定义提示音、图片与天气图标。

## 硬件方案

ESP32-WROOM-32E 单芯片（Wi-Fi/蓝牙内置）；对射红外检测放杯；NV3007 142×428 SPI 屏；
4 颗 WS2812 灯珠；外部 Flash（W25Q64 8MB）存放音频/图片资源；ESP32 内置 DAC + FM8002A 功放输出语音。

## 软件组成

| 目录 | 内容 |
|---|---|
| `firmware/` | 嵌入式固件（ESP-IDF v5.4 工程，目标 ESP32） |
| `app/` | Android 上位机（蓝牙管理、Wi-Fi 配网、资源自定义与上传） |
| `docs/` | 设计文档与跨端接口契约（资源文件格式、BLE 协议等） |

## 固件快速上手

需要 ESP-IDF v5.4.x（本工程在 v5.4.5 验证）。

2026-12-11已对当前v0.6.0源码完成Espressif Clang全量构建、8套固件主机测试和14个Android资源包的C侧校验；Clang包尚未烧录，标准GCC构建仍待复核。后续通过Android Studio补齐依赖，已生成新APK，28项Android单元测试全部通过。证据分别见 [固件构建记录](docs/构建验证记录_2026-12-11.md) 与 [Android构建记录](docs/安卓构建验证记录_2026-12-11.md)。

```bash
cd firmware
idf.py build
idf.py -p <COM口> flash
```

从仓库根目录运行 `python tools/firmware_release.py --build-dir firmware/build` 可先增量构建再生成带源码/镜像SHA256清单的烧录包；`python tools/auto_verify.py --check-package` 只检查包与当前源码，不连接设备。详细步骤见 [固件说明](firmware/README.md)。

- `sdkconfig` 不入库：每台机器首次 build 自动由 `sdkconfig.defaults` 生成
  （其中 `CONFIG_FREERTOS_HZ=1000` 为必须项，原因见文件内注释）。
- 开发验证板 4MB Flash；作品正式模组 8MB，换板时修改 `sdkconfig.defaults` 中 Flash 容量一项。
- 遇到中文路径导致构建异常时，请将工程放在纯英文路径下构建。

## 主机端单元测试（无需硬件）

统一入口：`python tools/run_host_tests.py --idf <ESP-IDF路径>`；烧录包检查回归：`python tools/test_firmware_release.py`。以下保留各模块手动运行方式。

```bash
# 在仓库根目录执行
gcc -std=c11 -Wall -Wextra -Werror \
    -I firmware/test/host/mock -I firmware/components/common/include -I firmware/components/control/include \
    firmware/components/control/control_logic.c firmware/test/host/control_logic_test.c \
    -o build_host_ctrl_test && ./build_host_ctrl_test

cd firmware
gcc -std=c11 -Wall -Wextra -Werror \
    -I test/host/mock -I components/voice/include \
    components/voice/wav_reader.c components/voice/pcm_convert.c \
    test/host/wav_reader_test.c -o build_host_wav_test && ./build_host_wav_test

# 存储服务（真实 FatFs + RAM 盘；需先在本机执行过一次 idf.py build）
sh test/host/run_storage_test.sh [ESP-IDF路径]

# BLE 帧层（编解码/流式重组/坏帧重同步）
gcc -std=gnu11 -Wall -Wextra -Werror -I test/host/mock -I components/ble/include \
    -I components/storage/include components/ble/ble_frame.c \
    components/storage/resource_format.c test/host/ble_frame_test.c \
    -o build_host_ble_test && ./build_host_ble_test

# 天气模块（WMO 映射 + JSON 解析，含真实接口响应样例）
gcc -std=gnu11 -Wall -Wextra -I test/host/mock -I components/network/include \
    -I $IDF/components/json/cJSON $IDF/components/json/cJSON/cJSON.c \
    components/network/weather_code.c components/network/weather_parse.c \
    test/host/weather_test.c -o build_host_weather_test && ./build_host_weather_test
```

## 文档索引

- `docs/资源格式与槽位表_v0.1_评审稿.md` —— 语音/图片/字库文件的字节级格式与槽位编号（两端共同遵循的契约）
- `docs/嵌入式软件设计.md` —— 四～十章：驱动层、存储与资源、任务与线程安全、状态机、启动流程、音频/屏幕、测试设计，附存储答辩问答
- `docs/上位机软件设计.md` —— 六～十章：资源格式要点、BLE 通信协议、异常处理、App 模块划分
- `docs/实机联调清单.md` —— 全部实机验证项与步骤（现在可做 / 到货后做）
