package com.smartwatercoaster.app.data.ble

import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.*
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import java.util.UUID

/**
 * 硬件协议参数配置（v0.1-draft 暂定默认值，待与 ESP32 固件签核确认后统一调整）
 */
data class BleProtocolConfig(
    val protocolVersion: String = "0.1-draft",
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
    suspend fun connect(device: BleDevice): AppResult<Int>
    suspend fun disconnect()

    suspend fun writeControl(payload: ByteArray): AppResult<Unit>
    suspend fun writeData(payload: ByteArray): AppResult<Unit>
}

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
) {
    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is UploadChunkParams) return false
        return taskId == other.taskId &&
            sequence == other.sequence &&
            offset == other.offset &&
            data.contentEquals(other.data)
    }

    override fun hashCode(): Int {
        var result = taskId.hashCode()
        result = 31 * result + sequence
        result = 31 * result + offset
        result = 31 * result + data.contentHashCode()
        return result
    }
}

interface BleManager {
    val isSimulatedMode: StateFlow<Boolean>
    val scannedDevices: StateFlow<List<BleDevice>>
    val isScanning: StateFlow<Boolean>
    val connectionState: StateFlow<ConnectionState>
    val currentDeviceInfo: StateFlow<DeviceInfo?>
    val protocolConfig: BleProtocolConfig

    suspend fun setSimulatedMode(enabled: Boolean)
    suspend fun startScan(): AppResult<Unit>
    suspend fun stopScan()
    suspend fun connect(device: BleDevice): AppResult<DeviceInfo>
    suspend fun disconnect()
    suspend fun refreshDeviceInfo(): AppResult<DeviceInfo>

    suspend fun readReminderConfig(): AppResult<ReminderConfig>
    suspend fun writeReminderConfig(config: ReminderConfig): AppResult<ReminderConfig>

    fun provisionWifi(request: WifiProvisionRequest): Flow<WifiProvisionState>

    suspend fun queryImageSlots(): AppResult<List<ImageSlotInfo>>
    suspend fun queryAudioSlots(): AppResult<List<AudioSlotInfo>>

    suspend fun sendUploadRequest(params: UploadStartParams): AppResult<Int>
    suspend fun sendUploadChunk(params: UploadChunkParams): AppResult<Unit>
    suspend fun sendUploadVerify(taskId: String, crc32: Long): AppResult<Unit>
    suspend fun sendUploadCommit(taskId: String): AppResult<Unit>
    suspend fun sendUploadCancel(taskId: String): AppResult<Unit>
}
