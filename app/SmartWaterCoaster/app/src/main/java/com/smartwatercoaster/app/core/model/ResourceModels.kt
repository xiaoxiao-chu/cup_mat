package com.smartwatercoaster.app.core.model

import com.smartwatercoaster.app.core.common.AppError

enum class ResourceType {
    IMAGE,
    AUDIO,
    RESOURCE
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
    val slotIndex: Int,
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
    val durationMs: Long? = null
) {
    val totalBytes: Int get() = payloadBytes.size

    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is UploadTaskRequest) return false
        return resourceType == other.resourceType &&
            slotIndex == other.slotIndex &&
            payloadBytes.contentEquals(other.payloadBytes) &&
            crc32 == other.crc32 &&
            displayName == other.displayName &&
            durationMs == other.durationMs
    }

    override fun hashCode(): Int {
        var result = resourceType.hashCode()
        result = 31 * result + slotIndex
        result = 31 * result + payloadBytes.contentHashCode()
        result = 31 * result + crc32.hashCode()
        result = 31 * result + displayName.hashCode()
        result = 31 * result + (durationMs?.hashCode() ?: 0)
        return result
    }
}

data class UploadProgress(
    val taskId: String? = null,
    val resourceType: ResourceType? = null,
    val slotIndex: Int? = null,
    val displayName: String = "",
    val state: UploadState = UploadState.IDLE,
    val bytesSent: Int = 0,
    val totalBytes: Int = 0,
    val currentChunk: Int = 0,
    val totalChunks: Int = 0,
    val retryCount: Int = 0,
    val statusMessage: String = "",
    val error: AppError? = null
) {
    val progressFraction: Float
        get() = if (totalBytes > 0) (bytesSent.toFloat() / totalBytes).coerceIn(0f, 1f) else 0f

    val progressPercent: Int
        get() = (progressFraction * 100f).toInt().coerceIn(0, 100)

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
