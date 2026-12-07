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

```bash
cd firmware
idf.py build
idf.py -p <COM口> flash
```

- `sdkconfig` 不入库：每台机器首次 build 自动由 `sdkconfig.defaults` 生成
  （其中 `CONFIG_FREERTOS_HZ=1000` 为必须项，原因见文件内注释）。
- 开发验证板 4MB Flash；作品正式模组 8MB，换板时修改 `sdkconfig.defaults` 中 Flash 容量一项。
- 遇到中文路径导致构建异常时，请将工程放在纯英文路径下构建。

## 主机端单元测试（无需硬件）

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
```

## 文档索引

- `docs/资源格式与槽位表_v0.1_评审稿.md` —— 语音/图片/字库文件的字节级格式与槽位编号（两端共同遵循的契约）
- `docs/嵌入式软件设计_补充章节_2026-12-06.md` —— 驱动层/存储/任务事件/状态机细化/启动流程/测试设计
- `docs/嵌入式软件设计_存储方案_详细稿_2026-12-06.md` —— FatFs 落盘方案与 storage 接口
- `docs/上位机软件设计_补充章节_2026-12-06.md` —— App 模块划分、BLE 协议细化、资源格式摘要

## 成员

- 黄纬赛（软件：嵌入式固件）
- 田鸿雅（汇报）
- 马帅
- 尚子歆