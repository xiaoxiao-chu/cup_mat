package com.smartwatercoaster.app.core.model

data class BleDevice(
    val id: String,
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
    RGB888,
    RGBA8888,
    JPEG,
    PNG
}

enum class AudioFormat {
    PCM_WAV
}

/** 图片目标规格（未确认硬件前采用临时默认值，可由设备能力动态覆盖） */
data class ImageSpec(
    val widthPx: Int = 428,
    val heightPx: Int = 142,
    val format: ImageFormat = ImageFormat.RGB565,
    val maxBytes: Int = 121680
)

/** 音频目标规格（未确认硬件前采用临时默认值，可由设备能力动态覆盖） */
data class AudioSpec(
    val format: AudioFormat = AudioFormat.PCM_WAV,
    val sampleRateHz: Int = 22_050,
    val bitsPerSample: Int = 16,
    val channels: Int = 1,
    val maxDurationMs: Long = 12_000L,
    val maxBytes: Int = 529372
)

/** 设备能力配置（提醒时长范围/步进、槽位数等） */
data class DeviceCapabilities(
    val minReminderMinutes: Int = 5,
    val maxReminderMinutes: Int = 180,
    val reminderStepMinutes: Int = 5,
    val imageSlotCount: Int = 4,
    val audioSlotCount: Int = 10,
    val supportsWifiProvisioning: Boolean = true,
    val wifi24GhzOnly: Boolean = true,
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
    val wifiConnected: Boolean = false,
    val wifiSsid: String? = null,
    val runState: String = "IDLE",
    val remainingSeconds: Int = 0,
    val internalTemperatureC: Float? = null,
    val overheat: Boolean = false,
    val displayReady: Boolean = false,
    val resourceStorageReady: Boolean = true,
    val weatherCity: String? = null,
    val weatherTemperatureC: Float? = null,
    val humidityPercent: Float? = null,
    val capabilities: DeviceCapabilities = DeviceCapabilities()
)
