# 智能提醒喝水杯垫 — 资源格式与处理规格说明（草案）

> **规范版本**：`v0.1-draft (Provisional — Pending Firmware Sign-off)`  
> **适用范围**：Android 上位机图片/音频预处理引擎（Media Layer）与 ESP32 下位机资源存储协议  
> **关键前置声明**：设计文档中引用的《`原理图v1.1改动说明_资源预算版.docx`》当前**缺失**（不在项目目录中），因此屏幕准确分辨率、色彩深度、Flash 分区大小、编解码器选型均为**暂定可配置模型（Spec-Driven）**，严禁在代码中硬编码为最终硬件常量。

---

## 1. 资源槽位定义（Resource Slots）

### 1.1 图片资源槽位（共 4 个）`[CONFIRMED]`

图片槽位数量与业务语义已在设计文档中明确确认：

| `slotId` | 槽位标识常量 | 中文名称 | 用途说明 | 状态 |
| :--- | :--- | :--- | :--- | :--- |
| `0` | `HOME_BACKGROUND` | 主界面背景 | 杯垫屏幕主界面底图 | `[CONFIRMED]` |
| `1` | `IDLE_EXPRESSION` | 待机表情 | 放杯待机或日常空闲状态显示表情 | `[CONFIRMED]` |
| `2` | `COUNTDOWN_EXPRESSION` | 倒计时表情 | 喝水倒计时运行期间显示表情 | `[CONFIRMED]` |
| `3` | `REMINDER_EXPRESSION` | 到时提醒表情 | 倒计时结束触发喝水提醒时显示表情 | `[CONFIRMED]` |

### 1.2 音频资源槽位（共 10 个：`0..9`）`[QUANTITY CONFIRMED / MAPPING PENDING]`

- **已确认**：共 10 个音频槽位（`slotId = 0..9`），涵盖放杯提示音、喝水提醒音等交互场景 `[CONFIRMED]`。
- **待确认**：`0..9` 每个编号对应的精确业务触发场景尚未与固件团队最终定版，以下映射为 `v0.1-draft` **暂定占位名称** `[PROVISIONAL / PENDING]`：

| `slotId` | 暂定标识常量 `[PROVISIONAL]` | 暂定中文名称 `[PROVISIONAL]` | 说明 |
| :--- | :--- | :--- | :--- |
| `0` | `CUP_PLACED` | 放杯提示音 | 检测到水杯放上杯垫时播放 |
| `1` | `DRINK_REMINDER` | 喝水提醒音 | 倒计时到时提醒喝水时播放 |
| `2` | `CUP_LIFTED` | 拿杯提示音 | 检测到水杯拿起时播放 |
| `3` | `DRINK_COMPLETED` | 喝水完成音效 | 完成一次喝水互动时播放 |
| `4` | `POWER_ON` | 开机提示音 | 设备上电启动时播放 |
| `5` | `BLE_CONNECTED` | 蓝牙连接提示音 | 与手机 APP 建立 BLE 连接时播放 |
| `6` | `WIFI_CONNECTED` | 配网成功提示音 | Wi-Fi 连接成功时播放 |
| `7` | `LOW_BATTERY` | 低电量提示音 | 电量低于阈值时播放 |
| `8` | `CUSTOM_SLOT_8` | 自定义音效 8 | 预留/待固件确认具体场景 |
| `9` | `CUSTOM_SLOT_9` | 自定义音效 9 | 预留/待固件确认具体场景 |

> **实现要求**：Android 端应将音频槽位的展示名称与描述集中配置于 `ResourceSlotRegistry`，后续固件确认精确映射后仅需修改配置表，不影响传输与存储逻辑。

---

## 2. 图片资源规格模型（Spec-Driven Image Specification）

为避免硬编码未确认的屏幕参数，Android 端 Media 层**必须**基于可注入的 `ImageResourceSpec` 数据模型执行裁剪、缩放、转码与校验。

### 2.1 `ImageResourceSpec` 配置模型

```kotlin
enum class ImageEncodingFormat {
    RGB565_LE,   // 原始 16-bit RGB565 小端序（常用于 ESP32 SPI LCD / LVGL）
    RGB565_BE,   // 原始 16-bit RGB565 大端序（部分 ST7789/GC9A01 驱动直接刷屏）
    JPEG,        // 压缩 JPEG（常用于 ESP32 TJpgDec / Flash 预算紧张场景）
    PNG          // 无损 PNG（常用于需要透明通道的表情图层）
}

enum class ImageScaleMode {
    CENTER_CROP, // 等比缩放并居中裁剪填满目标尺寸（推荐默认）
    FIT_CENTER,  // 等比缩放完整显示，空白处填充背景色
    STRETCH      // 拉伸填满（一般不推荐）
}

data class ImageResourceSpec(
    val targetWidth: Int,
    val targetHeight: Int,
    val encodingFormat: ImageEncodingFormat,
    val scaleMode: ImageScaleMode = ImageScaleMode.CENTER_CROP,
    val maxFileSizeBytes: Int,
    val jpegQuality: Int = 85,          // 仅 encodingFormat == JPEG 时生效
    val allowTransparency: Boolean = false,
    val backgroundFillRgb: Int = 0x000000,
    val includeHeader: Boolean = false  // 是否在 RGB565 前附加固件自定义头（如 LVGL bin header）
)
```

### 2.2 图片暂定默认值表 `[PROVISIONAL / PENDING]`

| 参数 | 暂定默认值 `[PROVISIONAL]` | 说明与待确认项 |
| :--- | :--- | :--- |
| 分辨率 (`targetWidth × targetHeight`) | `240 × 240 px` | 常见圆形/方形 ESP32 小屏（如 GC9A01 / ST7789）；须与屏幕选型及槽位是否分尺寸确认（Q14） |
| 编码格式 (`encodingFormat`) | `RGB565_LE`（同时实现 `JPEG` / `PNG` 编码器） | 待固件确认是否采用 RGB565 原始像素、字节序（LE vs BE）、LVGL `.bin` 或 JPEG/PNG（Q15） |
| 单张最大体积 (`maxFileSizeBytes`) | `122,880 bytes` (120 KB) | `240 × 240 × 2 = 115,200 bytes`，预留少量文件头空间；若为 JPEG 可降至 `32~64 KB`（Q16） |
| 缩放策略 (`scaleMode`) | `CENTER_CROP`（支持用户交互裁剪） | 用户在 APP 内可拖动/缩放选区，最终输出严格等于目标宽高 |
| 透明通道 (`allowTransparency`) | `false` | 若表情槽位 `1..3` 需要叠在主界面背景之上，可能需支持 `PNG` 或 `RGB565A8`（Q17） |

### 2.3 Android 端图片处理流水线

```text
相册选图 (URI)
  └─► 1. 解码与方向校正（读取 EXIF Orientation，防止旋转 90°/180°）
  └─► 2. 用户裁剪 / 按 ImageScaleMode 缩放到 targetWidth × targetHeight
  └─► 3. 格式转码（按 ImageEncodingFormat 输出 RGB565_LE / RGB565_BE / JPEG / PNG）
         ※ 若 JPEG 超出 maxFileSizeBytes，自动按步长降低 jpegQuality（如 85 → 75 → 65 → 50）直至满足上限或报错
  └─► 4. 规格与体积校验（精确宽高、字节数 ≤ maxFileSizeBytes、非空校验）
  └─► 5. 计算完整校验和（默认 CRC32）并生成 ResourceMetadata
  └─► 6. 输出待上传二进制文件 + 供 APP 预览的 Bitmap
```

---

## 3. 音频资源规格模型（Spec-Driven Audio Specification）

与图片一致，音频预处理引擎**必须**基于可注入的 `AudioResourceSpec` 模型，支持从本地导入文件（MP3/WAV/M4A/OGG 等）及后续录音源统一转码为下位机可播放格式。

### 3.1 `AudioResourceSpec` 配置模型

```kotlin
enum class AudioEncodingFormat {
    WAV_PCM,     // 标准 RIFF WAV 封装 PCM（通用、固件解析极简）
    RAW_PCM,     // 无文件头纯 PCM 裸流（由固件按固定采样率直接喂给 I2S/DAC）
    MP3,         // MP3 压缩格式（省 Flash，需 ESP32 端具备软解或解码芯片）
    ADPCM        // IMA-ADPCM 4-bit 压缩（体积为 PCM 的 1/4，适合小 Flash）
}

data class AudioResourceSpec(
    val encodingFormat: AudioEncodingFormat,
    val sampleRateHz: Int,
    val channels: Int,                  // 1 = Mono, 2 = Stereo
    val bitDepth: Int,                  // 8 或 16 (signed little-endian)
    val minDurationMs: Int = 300,
    val maxDurationMs: Int,
    val maxFileSizeBytes: Int,
    val mp3BitrateKbps: Int = 64        // 仅 encodingFormat == MP3 时生效
)
```

### 3.2 音频暂定默认值表 `[PROVISIONAL / PENDING]`

| 参数 | 暂定默认值 `[PROVISIONAL]` | 说明与待确认项 |
| :--- | :--- | :--- |
| 封装与编码 (`encodingFormat`) | `WAV_PCM`（同时支持 `RAW_PCM` 输出） | 待固件确认是 WAV PCM、纯 PCM、ADPCM 还是 MP3（Q18） |
| 采样率 (`sampleRateHz`) | `16000 Hz` | 常见 ESP32 语音提示采样率（备选 `8000` / `22050` / `24000` / `44100 Hz`）（Q19） |
| 声道数 (`channels`) | `1`（单声道 Mono） | 杯垫通常为单扬声器，单声道可减半体积（Q19） |
| 位深 (`bitDepth`) | `16-bit`（Signed Little-Endian） | 标准 I2S / MAX98357A 等常见功放输入格式（Q19） |
| 最短时长 (`minDurationMs`) | `300 ms` | 避免误传静音或空文件 |
| 最长时长 (`maxDurationMs`) | `5,000 ms`（5 秒） | 待固件根据 Flash 预算确认单槽位最大时长（Q20） |
| 单条最大体积 (`maxFileSizeBytes`) | `163,840 bytes`（160 KB） | 16kHz × 1ch × 16-bit × 5s = `160,000 bytes` + 44B WAV header（Q20） |

### 3.3 Android 端音频处理流水线

```text
本地音频选择 (URI) / 录音采集
  └─► 1. 解析源媒体元信息（时长、采样率、声道、编码）
  └─► 2. 使用 MediaExtractor + MediaCodec 解码为线性 PCM
  └─► 3. 声道混音（Stereo → Mono）与重采样（Resample → target sampleRateHz）
  └─► 4. 时长裁剪/校验（若超过 maxDurationMs：支持用户裁剪或直接校验拦截）
  └─► 5. 编码封装（按 AudioEncodingFormat 输出标准 44-byte RIFF WAV 或 RAW PCM）
  └─► 6. 体积与完整性校验（≤ maxFileSizeBytes，时长在 [minDurationMs, maxDurationMs]）
  └─► 7. 计算完整校验和（默认 CRC32）并生成 ResourceMetadata
```

---

## 4. 动态规格覆盖机制（Spec Override Priority）

为确保固件更新规格后 Android 端尽可能免发版或低成本适配，采用三级优先级加载资源规格：

1. **最高优先级**：BLE 连接后通过 `GET_DEVICE_INFO (0x01)` 由 ESP32 实时返回的 `resourceSpecs`。
2. **次优先级**：本地 `ResourceSpecProvider` 中针对特定槽位（Slot Override）的配置（例如：若主界面背景为 `240×240` 而表情图标为 `120×120`）。
3. **默认兜底**：`v0.1-draft` 暂定默认规格（`ProvisionalDefaultSpecs`），用于未连接设备时的本地离线预览与 Fake BLE 测试。

---

## 5. 资源存储预算估算与缺失文档警示

> [!WARNING]
> 设计文档中引用的 **《`原理图v1.1改动说明_资源预算版.docx`》** 当前缺失。以下容量计算**仅为基于暂定默认值的估算参考，绝非真实硬件 Flash 分区预算**！

| 资源类别 | 槽位数 | 暂定单槽位上限 `[PROVISIONAL]` | 暂定合计上限（估算） |
| :--- | :--- | :--- | :--- |
| 图片槽位 (`0..3`) | 4 | `120 KB`（240×240 RGB565） | `480 KB` |
| 音频槽位 (`0..9`) | 10 | `160 KB`（16kHz 16-bit Mono 5s WAV） | `1,600 KB` |
| **合计（不含 Staging 临时区）** | **14** | - | **约 `2.03 MB`** |
| **含单槽位原子回滚 Staging 区** | +1 临时区 | `160 KB` | **约 `2.19 MB`** |

- 若 ESP32 外挂 Flash 为 `4 MB`（扣除固件程序区、OTA 分区、NVS 后，可用资源区可能仅 `1 MB ~ 1.5 MB`），则极可能需要：
  - 图片改用 `JPEG` 压缩或更小分辨率（如 `160×160` / `128×128`）；
  - 音频改用 `8kHz/16kHz ADPCM`、`MP3` 或缩短单条最大时长（如 `2~3 秒`）。
- 因此，**尽快获取《`原理图v1.1改动说明_资源预算版.docx`》并与固件确认 Flash 预算（Q22）为 P0 级联调前置任务**。
