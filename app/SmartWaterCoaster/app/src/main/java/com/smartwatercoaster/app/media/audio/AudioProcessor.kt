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

    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is ProcessedAudio) return false
        return encodedBytes.contentEquals(other.encodedBytes) &&
            durationMs == other.durationMs &&
            sampleRateHz == other.sampleRateHz &&
            channels == other.channels &&
            bitsPerSample == other.bitsPerSample &&
            crc32 == other.crc32
    }

    override fun hashCode(): Int {
        var result = encodedBytes.contentHashCode()
        result = 31 * result + durationMs.hashCode()
        result = 31 * result + sampleRateHz
        result = 31 * result + channels
        result = 31 * result + bitsPerSample
        result = 31 * result + crc32.hashCode()
        return result
    }
}

interface AudioProcessor {
    suspend fun extractMetadata(uri: Uri): AppResult<AudioMetadata>

    suspend fun processAudio(
        uri: Uri,
        trimRange: TrimRange,
        targetSpec: AudioSpec
    ): AppResult<ProcessedAudio>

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
