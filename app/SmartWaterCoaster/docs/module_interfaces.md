# 模块冻结接口契约（Module Interfaces）

> 本文档定义 `com.smartwatercoaster.app` 各核心模块的冻结 Kotlin 数据模型与接口签名。  
> 所有并行开发角色（UI、BLE/Device、Media、Transfer）必须严格遵循以下包名、类名、枚举值及方法签名进行编码。

---

## 1. Core 通用类型（`com.smartwatercoaster.app.core.common`）

```kotlin
package com.smartwatercoaster.app.core.common

import kotlinx.coroutines.CoroutineDispatcher

sealed class AppError(open val message: String, open val cause: Throwable? = null) {
    // 权限与蓝牙环境
    data class BluetoothUnavailable(override val message: String = "当前设备不支持蓝牙") : AppError(message)
    data class BluetoothDisabled(override val message: String = "蓝牙未开启，请先开启蓝牙") : AppError(message)
    data class PermissionDenied(val missingPermissions: List<String>, override val message: String = "缺少必要的蓝牙权限") : AppError(message)

    // 连接与协议
    data class BleDisconnected(override val message: String = "蓝牙连接已断开") : AppError(message)
    data class BleTimeout(override val message: String = "设备响应超时") : AppError(message)
    data class DeviceRejected(val code: Int, override val message: String) : AppError(message)
    data class ProtocolError(override val message: String, override val cause: Throwable? = null) : AppError(message, cause)

    // 校验与存储
    data class ValidationError(override val message: String) : AppError(message)
    data class InsufficientStorage(val requiredBytes: Long, val availableBytes: Long, override val message: String = "杯垫存储空间不足") : AppError(message)

    // 媒体与传输
    data class MediaProcessError(override val message: String, override val cause: Throwable? = null) : AppError(message, cause)
    data class TransferBusy(override val message: String = "当前已有资源正在传输中，请稍候") : AppError(message)
    data class VerificationFailed(override val message: String = "设备校验资源失败") : AppError(message)
    data class Cancelled(override val message: String = "操作已取消") : AppError(message)
    data class Unknown(override val message: String = "发生未知错误", override val cause: Throwable? = null) : AppError(message, cause)
}

sealed interface AppResult<out T> {
    data class Success<T>(val data: T) : AppResult<T>
    data class Error(val error: AppError) : AppResult<Nothing>
}

interface DispatchersProvider {
    val main: CoroutineDispatcher
    val io: CoroutineDispatcher
    val default: CoroutineDispatcher
}
```

---

## 2. Core 数据模型（`com.smartwatercoaster.app.core.model`）

### 2.1 设备与蓝牙模型（`BleModels.kt`, `DeviceModels.kt`）

```kotlin
package com.smartwatercoaster.app.core.model

data class BleDevice(
    val id: String,          // MAC 地址或模拟设备唯一 ID
    val name: String,
    val rssi: Int,
    val isSimulated: Boolean = false
)

sealed interface ConnectionState {
    data object Disconnected : ConnectionState
    data class Connecting(val device: BleDevice) : ConnectionState
    data class Connected(val device: BleDevice, val deviceInfo: DeviceInfo) : ConnectionState
    data class ConnectionFailed(val device: BleDevice?, val reason: String) : ConnectionState
    data class ConnectionLost(val device: BleDevice, val reason: String) : ConnectionState
}

enum class ImageFormat {
    RGB565,
    JPEG,
    PNG
}

enum class AudioFormat {
    PCM_WAV
}

/** 图片目标规格（未确认硬件前采用临时默认值） */
data class ImageSpec(
    val widthPx: Int = 240,
    val heightPx: Int = 240,
    val format: ImageFormat = ImageFormat.RGB565,
    val maxBytes: Int = 128 * 1024
)

/** 音频目标规格（未确认硬件前采用临时默认值） */
data class AudioSpec(
    val format: AudioFormat = AudioFormat.PCM_WAV,
    val sampleRateHz: Int = 16_000,
    val bitsPerSample: Int = 16,
    val channels: Int = 1,
    val maxDurationMs: Long = 10_000L,
    val maxBytes: Int = 320 * 1024
)

/** 设备能力配置（提醒时长范围/步进、槽位数等） */
data class DeviceCapabilities(
    val minReminderMinutes: Int = 5,
    val maxReminderMinutes: Int = 180,
    val reminderStepMinutes: Int = 5,
    val imageSlotCount: Int = 4,
    val audioSlotCount: Int = 10,
    val supportsWifiProvisioning: Boolean = true,
    val maxChunkBytes: Int = 180
)

data class DeviceInfo(
    val deviceId: String,
    val deviceName: String,
    val firmwareVersion: String,
    val imageSpec: ImageSpec = ImageSpec(),
    val audioSpec: AudioSpec = AudioSpec(),
    val storageTotalBytes: Long,
    val storageFreeBytes: Long,
    val capabilities: DeviceCapabilities = DeviceCapabilities()
)
```

### 2.2 提醒时长与 Wi-Fi 配网模型（`ReminderModels.kt`, `WifiModels.kt`）

```kotlin
package com.smartwatercoaster.app.core.model

data class ReminderConfig(
    val intervalMinutes: Int
)

/** 安全约束：覆写 toString 禁止暴露明文密码 */
data class WifiProvisionRequest(
    val ssid: String,
    val password: String
) {
    override fun toString(): String = "WifiProvisionRequest(ssid='$ssid', password='***')"
}

sealed interface WifiProvisionState {
    data object Idle : WifiProvisionState
    data object Sending : WifiProvisionState
    data object Accepted : WifiProvisionState
    data object Connecting : WifiProvisionState
    data class Connected(val ipAddress: String? = null) : WifiProvisionState
    data class Saved(val ssid: String) : WifiProvisionState
    data class Failed(val reason: String, val errorCode: Int? = null) : WifiProvisionState
}
```

### 2.3 资源槽位与上传状态机模型（`ResourceModels.kt`, `UploadModels.kt`）

```kotlin
package com.smartwatercoaster.app.core.model

enum class ResourceType {
    IMAGE,
    AUDIO
}

/** 固定 4 个图片槽位 */
enum class ImageSlotType(val slotIndex: Int, val displayName: String) {
    MAIN_BACKGROUND(0, "主界面背景"),
    IDLE_EXPRESSION(1, "待机表情"),
    COUNTDOWN_EXPRESSION(2, "倒计时表情"),
    REMINDER_EXPRESSION(3, "到时提醒表情");

    companion object {
        fun fromIndex(index: Int): ImageSlotType? = entries.find { it.slotIndex == index }
    }
}

enum class SlotStatus {
    EMPTY,
    OCCUPIED,
    DEFAULT_BUILTIN
}

data class ImageSlotInfo(
    val slotType: ImageSlotType,
    val status: SlotStatus,
    val sizeBytes: Long = 0L,
    val checksumCrc32: Long? = null,
    val label: String? = null
)

data class AudioSlotInfo(
    val slotIndex: Int, // 0..9
    val displayName: String = "提示音 ${slotIndex + 1}",
    val status: SlotStatus,
    val durationMs: Long = 0L,
    val sizeBytes: Long = 0L,
    val checksumCrc32: Long? = null
)

/** 统一资源上传 11 状态机（严格冻结，不可增删改名） */
enum class UploadState {
    IDLE,
    PREPARING,
    READY,
    REQUESTING,
    TRANSFERRING,
    VERIFYING,
    COMMITTING,
    SUCCESS,
    FAILED,
    CANCELLING,
    CANCELLED
}

data class UploadTaskRequest(
    val resourceType: ResourceType,
    val slotIndex: Int,
    val payloadBytes: ByteArray,
    val crc32: Long,
    val displayName: String,
    val durationMs: Long? = null // 仅音频使用
) {
    val totalBytes: Int get() = payloadBytes.size
}

data class UploadProgress(
    val taskId: String? = null,
    val resourceType: ResourceType? = null,
    val slotIndex: Int? = null,
    val state: UploadState = UploadState.IDLE,
    val bytesSent: Int = 0,
    val totalBytes: Int = 0,
    val currentChunk: Int = 0,
    val totalChunks: Int = 0,
    val retryCount: Int = 0,
    val statusMessage: String = "",
    val error: com.smartwatercoaster.app.core.common.AppError? = null
) {
    val progressFraction: Float
        get() = if (totalBytes > 0) (bytesSent.toFloat() / totalBytes).coerceIn(0f, 1f) else 0f

    val isActive: Boolean
        get() = state in setOf(
            UploadState.PREPARING,
            UploadState.READY,
            UploadState.REQUESTING,
            UploadState.TRANSFERRING,
            UploadState.VERIFYING,
            UploadState.COMMITTING,
            UploadState.CANCELLING
        )
}
```

---

## 3. BLE 与协议层接口（`com.smartwatercoaster.app.data.ble`）

### 3.1 协议临时配置（`BleProtocolConfig.kt`）

```kotlin
package com.smartwatercoaster.app.data.ble

import java.util.UUID

/**
 * 硬件协议参数配置（当前为未确认固件前的临时默认值，后续对接真机只需修改此处）
 */
data class BleProtocolConfig(
    val serviceUuid: UUID = UUID.fromString("0000FFF0-0000-1000-8000-00805F9B34FB"),
    val controlWriteUuid: UUID = UUID.fromString("0000FFF1-0000-1000-8000-00805F9B34FB"),
    val dataWriteUuid: UUID = UUID.fromString("0000FFF2-0000-1000-8000-00805F9B34FB"),
    val notifyUuid: UUID = UUID.fromString("0000FFF3-0000-1000-8000-00805F9B34FB"),
    val requestedMtu: Int = 247,
    val defaultChunkSize: Int = 180,
    val commandTimeoutMs: Long = 5_000L,
    val chunkAckTimeoutMs: Long = 3_000L,
    val maxChunkRetries: Int = 3
)
```

### 3.2 底层 `BleClient` 接口（`BleClient.kt`）

供 `RealBleClient`（Android GATT）与 `FakeBleClient`（模拟杯垫）分别实现：

```kotlin
package com.smartwatercoaster.app.data.ble

import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.BleDevice
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow

sealed interface LowLevelConnectionEvent {
    data object Disconnected : LowLevelConnectionEvent
    data class Connecting(val device: BleDevice) : LowLevelConnectionEvent
    data class Connected(val device: BleDevice, val negotiatedMtu: Int) : LowLevelConnectionEvent
    data class UnexpectedDisconnect(val device: BleDevice, val reason: String) : LowLevelConnectionEvent
    data class ConnectError(val device: BleDevice, val reason: String) : LowLevelConnectionEvent
}

interface BleClient {
    val isSimulated: Boolean
    val scannedDevices: StateFlow<List<BleDevice>>
    val isScanning: StateFlow<Boolean>
    val connectionEvents: StateFlow<LowLevelConnectionEvent>
    val incomingNotifications: SharedFlow<ByteArray>

    suspend fun startScan(): AppResult<Unit>
    suspend fun stopScan()
    suspend fun connect(device: BleDevice): AppResult<Int> // 返回协商后的 MTU
    suspend fun disconnect()

    /** 写入控制通道（指令帧） */
    suspend fun writeControl(payload: ByteArray): AppResult<Unit>

    /** 写入数据通道（资源分包帧） */
    suspend fun writeData(payload: ByteArray): AppResult<Unit>
}
```

### 3.3 业务层 `BleManager` 接口（`BleManager.kt`）

面向 ViewModel 与 `UploadManager` 的统一高层设备接口：

```kotlin
package com.smartwatercoaster.app.data.ble

import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.*
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.StateFlow

/** 单次资源上传会话参数（由 UploadManager 驱动） */
data class UploadStartParams(
    val taskId: String,
    val resourceType: ResourceType,
    val slotIndex: Int,
    val totalBytes: Int,
    val crc32: Long,
    val chunkSize: Int,
    val durationMs: Long? = null
)

data class UploadChunkParams(
    val taskId: String,
    val sequence: Int,
    val offset: Int,
    val data: ByteArray
)

interface BleManager {
    val scannedDevices: StateFlow<List<BleDevice>>
    val isScanning: StateFlow<Boolean>
    val connectionState: StateFlow<ConnectionState>
    val currentDeviceInfo: StateFlow<DeviceInfo?>
    val protocolConfig: BleProtocolConfig

    // F01: 扫描、连接与设备信息
    suspend fun startScan(): AppResult<Unit>
    suspend fun stopScan()
    suspend fun connect(device: BleDevice): AppResult<DeviceInfo>
    suspend fun disconnect()
    suspend fun refreshDeviceInfo(): AppResult<DeviceInfo>

    // F02: 提醒时长
    suspend fun readReminderConfig(): AppResult<ReminderConfig>
    suspend fun writeReminderConfig(config: ReminderConfig): AppResult<ReminderConfig>

    // F03: Wi-Fi 配网（流式返回 Accepted -> Connecting -> Connected -> Saved / Failed）
    fun provisionWifi(request: WifiProvisionRequest): Flow<WifiProvisionState>

    // F04 & F05: 槽位查询
    suspend fun queryImageSlots(): AppResult<List<ImageSlotInfo>>
    suspend fun queryAudioSlots(): AppResult<List<AudioSlotInfo>>

    // F06: 资源传输协议原语（由 UploadManager 调用）
    suspend fun sendUploadRequest(params: UploadStartParams): AppResult<Int> // 返回设备确认的 chunkSize
    suspend fun sendUploadChunk(params: UploadChunkParams): AppResult<Unit>  // 等待该分包 ACK
    suspend fun sendUploadVerify(taskId: String, crc32: Long): AppResult<Unit> // 等待校验 ACK
    suspend fun sendUploadCommit(taskId: String): AppResult<Unit>            // 等待落盘提交 ACK
    suspend fun sendUploadCancel(taskId: String): AppResult<Unit>
}
```

---

## 4. 媒体处理模块接口

### 4.1 图片处理（`com.smartwatercoaster.app.media.image`）

```kotlin
package com.smartwatercoaster.app.media.image

import android.graphics.Bitmap
import android.net.Uri
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.ImageSpec

/** 归一化裁剪框（0f..1f），与原图分辨率无关 */
data class CropRect(
    val left: Float = 0f,
    val top: Float = 0f,
    val right: Float = 1f,
    val bottom: Float = 1f
)

data class ProcessedImage(
    val previewBitmap: Bitmap,
    val encodedBytes: ByteArray,
    val widthPx: Int,
    val heightPx: Int,
    val crc32: Long
) {
    val sizeBytes: Int get() = encodedBytes.size
}

interface ImageProcessor {
    /** 加载适合界面预览的降采样 Bitmap */
    suspend fun loadPreview(uri: Uri, maxDimensionPx: Int = 1024): AppResult<Bitmap>

    /** 按裁剪框、目标规格缩放并编码为设备所需字节流 */
    suspend fun processImage(
        uri: Uri,
        cropRect: CropRect,
        targetSpec: ImageSpec
    ): AppResult<ProcessedImage>

    /** 校验处理后的图片是否符合设备规格与剩余存储 */
    fun validateImage(
        image: ProcessedImage,
        targetSpec: ImageSpec,
        availableStorageBytes: Long
    ): AppResult<Unit>
}
```

### 4.2 音频处理与试听（`com.smartwatercoaster.app.media.audio`）

```kotlin
package com.smartwatercoaster.app.media.audio

import android.net.Uri
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.AudioSpec
import kotlinx.coroutines.flow.StateFlow

data class AudioMetadata(
    val displayName: String,
    val durationMs: Long,
    val sampleRateHz: Int,
    val channels: Int,
    val mimeType: String
)

data class TrimRange(
    val startMs: Long,
    val endMs: Long
) {
    val durationMs: Long get() = (endMs - startMs).coerceAtLeast(0L)
}

data class ProcessedAudio(
    val encodedBytes: ByteArray,
    val durationMs: Long,
    val sampleRateHz: Int,
    val channels: Int,
    val bitsPerSample: Int,
    val crc32: Long
) {
    val sizeBytes: Int get() = encodedBytes.size
}

interface AudioProcessor {
    /** 解析本地音频元信息（时长、采样率、声道） */
    suspend fun extractMetadata(uri: Uri): AppResult<AudioMetadata>

    /** 解码、按 TrimRange 裁剪并转码为设备目标格式（如 PCM WAV） */
    suspend fun processAudio(
        uri: Uri,
        trimRange: TrimRange,
        targetSpec: AudioSpec
    ): AppResult<ProcessedAudio>

    /** 校验时长、文件体积与剩余空间 */
    fun validateAudio(
        audio: ProcessedAudio,
        targetSpec: AudioSpec,
        availableStorageBytes: Long
    ): AppResult<Unit>
}

data class AudioPlaybackState(
    val isLoaded: Boolean = false,
    val isPlaying: Boolean = false,
    val positionMs: Long = 0L,
    val durationMs: Long = 0L,
    val errorMessage: String? = null
)

interface AudioPlayer {
    val playbackState: StateFlow<AudioPlaybackState>

    suspend fun load(uri: Uri): AppResult<Unit>
    fun play(startMs: Long? = null, endMs: Long? = null)
    fun pause()
    fun seekTo(positionMs: Long)
    fun stop()
    fun release()
}
```

---

## 5. 资源传输管理接口（`com.smartwatercoaster.app.transfer`）

```kotlin
package com.smartwatercoaster.app.transfer

import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.UploadProgress
import com.smartwatercoaster.app.core.model.UploadTaskRequest
import kotlinx.coroutines.flow.StateFlow

interface UploadManager {
    val uploadProgress: StateFlow<UploadProgress>

    /**
     * 启动资源上传（内部强制单任务互斥锁）。
     * 状态严格按 IDLE -> PREPARING -> READY -> REQUESTING -> TRANSFERRING -> VERIFYING -> COMMITTING -> SUCCESS 流转。
     * 仅在设备返回最终 Verify + Commit ACK 后才进入 SUCCESS。
     */
    suspend fun startUpload(request: UploadTaskRequest): AppResult<Unit>

    /** 取消当前进行中的任务，进入 CANCELLING -> CANCELLED */
    suspend fun cancelUpload()

    /** 将终态（SUCCESS / FAILED / CANCELLED）重置为 IDLE */
    fun resetState()
}
```

---

## 6. 轻量本地偏好接口（`com.smartwatercoaster.app.data.prefs`）

```kotlin
package com.smartwatercoaster.app.data.prefs

import kotlinx.coroutines.flow.Flow

data class LastConnectedDevice(
    val id: String,
    val name: String
)

interface AppPreferences {
    /** 是否启用模拟 BLE 模式（默认在无硬件调试阶段可设为 true 或由用户切换） */
    val useSimulatedBle: Flow<Boolean>
    val lastConnectedDevice: Flow<LastConnectedDevice?>

    suspend fun setUseSimulatedBle(enabled: Boolean)
    suspend fun saveLastConnectedDevice(device: LastConnectedDevice)
    suspend fun clearLastConnectedDevice()
}
```
