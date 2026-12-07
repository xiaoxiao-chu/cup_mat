package com.smartwatercoaster.app.media.audio

import android.content.Context
import android.media.MediaCodec
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMetadataRetriever
import android.net.Uri
import android.provider.OpenableColumns
import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.common.DispatchersProvider
import com.smartwatercoaster.app.core.model.AudioSpec
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

/**
 * Pure JVM PCM/WAV helper for unit-testable decoding, trimming, downmixing, resampling, and WAV encoding.
 */
object PcmWavCodec {

    data class DecodedWav(
        val samples: ShortArray,
        val sampleRateHz: Int,
        val channels: Int,
        val bitsPerSample: Int
    ) {
        val durationMs: Long
            get() {
                if (sampleRateHz <= 0 || channels <= 0) return 0L
                val totalFrames = samples.size.toLong() / channels.toLong()
                return (totalFrames * 1000L) / sampleRateHz.toLong()
            }

        override fun equals(other: Any?): Boolean {
            if (this === other) return true
            if (other !is DecodedWav) return false
            return samples.contentEquals(other.samples) &&
                sampleRateHz == other.sampleRateHz &&
                channels == other.channels &&
                bitsPerSample == other.bitsPerSample
        }

        override fun hashCode(): Int {
            var result = samples.contentHashCode()
            result = 31 * result + sampleRateHz
            result = 31 * result + channels
            result = 31 * result + bitsPerSample
            return result
        }
    }

    fun isWavHeader(bytes: ByteArray): Boolean {
        if (bytes.size < 12) return false
        return bytes[0] == 'R'.code.toByte() &&
            bytes[1] == 'I'.code.toByte() &&
            bytes[2] == 'F'.code.toByte() &&
            bytes[3] == 'F'.code.toByte() &&
            bytes[8] == 'W'.code.toByte() &&
            bytes[9] == 'A'.code.toByte() &&
            bytes[10] == 'V'.code.toByte() &&
            bytes[11] == 'E'.code.toByte()
    }

    fun parseWav(bytes: ByteArray): DecodedWav {
        require(bytes.size >= 44 && isWavHeader(bytes)) { "无效的 WAV 文件头" }

        val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        var offset = 12
        var audioFormat = -1
        var channels = -1
        var sampleRateHz = -1
        var bitsPerSample = -1
        var dataOffset = -1
        var dataSize = -1

        while (offset + 8 <= bytes.size) {
            val chunkId = String(bytes, offset, 4, Charsets.US_ASCII)
            val chunkSize = buffer.getInt(offset + 4)
            val chunkDataStart = offset + 8
            if (chunkSize < 0 || chunkDataStart > bytes.size) {
                break
            }
            val safeChunkSize = chunkSize.coerceAtMost(bytes.size - chunkDataStart)

            when (chunkId) {
                "fmt " -> {
                    require(safeChunkSize >= 16) { "WAV fmt 块不完整" }
                    audioFormat = buffer.getShort(chunkDataStart).toInt() and 0xFFFF
                    channels = buffer.getShort(chunkDataStart + 2).toInt() and 0xFFFF
                    sampleRateHz = buffer.getInt(chunkDataStart + 4)
                    bitsPerSample = buffer.getShort(chunkDataStart + 14).toInt() and 0xFFFF
                }
                "data" -> {
                    dataOffset = chunkDataStart
                    dataSize = safeChunkSize
                }
            }

            if (audioFormat != -1 && dataOffset != -1) {
                break
            }
            // RIFF chunks are padded to even byte boundaries; use Long arithmetic to prevent Int overflow
            val paddedSize = chunkSize.toLong() + (chunkSize.toLong() and 1L)
            val nextOffset = chunkDataStart.toLong() + paddedSize
            if (nextOffset <= offset.toLong() || nextOffset > bytes.size.toLong()) {
                break
            }
            offset = nextOffset.toInt()
        }

        require(audioFormat == 1) { "仅支持 PCM 编码的 WAV（audioFormat=$audioFormat）" }
        require(channels > 0 && sampleRateHz > 0) { "WAV 声道数或采样率无效" }
        require(dataOffset >= 0 && dataSize >= 0) { "WAV 缺少 data 数据块" }

        val samples = when (bitsPerSample) {
            16 -> {
                val sampleCount = dataSize / 2
                ShortArray(sampleCount) { index ->
                    buffer.getShort(dataOffset + index * 2)
                }
            }
            8 -> {
                ShortArray(dataSize) { index ->
                    val unsigned = bytes[dataOffset + index].toInt() and 0xFF
                    ((unsigned - 128) shl 8).toShort()
                }
            }
            else -> throw IllegalArgumentException("不支持的 WAV 位深: $bitsPerSample")
        }

        return DecodedWav(
            samples = samples,
            sampleRateHz = sampleRateHz,
            channels = channels,
            bitsPerSample = 16
        )
    }

    fun trimPcm(
        samples: ShortArray,
        sampleRateHz: Int,
        channels: Int,
        startMs: Long,
        endMs: Long
    ): ShortArray {
        if (samples.isEmpty() || sampleRateHz <= 0 || channels <= 0 || endMs <= startMs) {
            return ShortArray(0)
        }
        val totalFrames = samples.size / channels
        val startFrame = ((startMs.coerceAtLeast(0L) * sampleRateHz) / 1000L)
            .toInt()
            .coerceIn(0, totalFrames)
        val endFrame = ((endMs.coerceAtLeast(0L) * sampleRateHz) / 1000L)
            .toInt()
            .coerceIn(startFrame, totalFrames)

        val startIndex = startFrame * channels
        val endIndex = endFrame * channels
        return samples.copyOfRange(startIndex, endIndex)
    }

    fun downmixToMono(interleaved: ShortArray, channels: Int): ShortArray {
        if (interleaved.isEmpty() || channels <= 1) {
            return interleaved.copyOf()
        }
        val frameCount = interleaved.size / channels
        val mono = ShortArray(frameCount)
        for (frame in 0 until frameCount) {
            var sum = 0
            val base = frame * channels
            for (ch in 0 until channels) {
                sum += interleaved[base + ch].toInt()
            }
            mono[frame] = (sum / channels)
                .coerceIn(Short.MIN_VALUE.toInt(), Short.MAX_VALUE.toInt())
                .toShort()
        }
        return mono
    }

    fun resampleLinear(
        samples: ShortArray,
        sourceRateHz: Int,
        targetRateHz: Int
    ): ShortArray {
        if (samples.isEmpty() || sourceRateHz <= 0 || targetRateHz <= 0) {
            return ShortArray(0)
        }
        if (sourceRateHz == targetRateHz) {
            return samples.copyOf()
        }

        val outputLength = ((samples.size.toLong() * targetRateHz.toLong()) / sourceRateHz.toLong())
            .toInt()
            .coerceAtLeast(1)
        val output = ShortArray(outputLength)
        val ratio = sourceRateHz.toDouble() / targetRateHz.toDouble()
        val lastIndex = samples.size - 1

        for (i in 0 until outputLength) {
            val srcPos = i * ratio
            val index0 = srcPos.toInt().coerceIn(0, lastIndex)
            val index1 = (index0 + 1).coerceAtMost(lastIndex)
            val frac = srcPos - index0
            val interpolated = samples[index0] * (1.0 - frac) + samples[index1] * frac
            output[i] = interpolated.roundToInt()
                .coerceIn(Short.MIN_VALUE.toInt(), Short.MAX_VALUE.toInt())
                .toShort()
        }
        return output
    }

    fun encodeWav(
        samples: ShortArray,
        sampleRateHz: Int,
        channels: Int = 1,
        bitsPerSample: Int = 16
    ): ByteArray {
        require(sampleRateHz > 0) { "sampleRateHz 必须大于 0" }
        require(channels > 0) { "channels 必须大于 0" }
        require(bitsPerSample == 16) { "仅支持 16-bit PCM WAV 编码" }

        val bytesPerSample = bitsPerSample / 8
        val dataSize = samples.size * bytesPerSample
        val byteRate = sampleRateHz * channels * bytesPerSample
        val blockAlign = channels * bytesPerSample
        val totalSize = 44 + dataSize

        val buffer = ByteBuffer.allocate(totalSize).order(ByteOrder.LITTLE_ENDIAN)
        // RIFF header
        buffer.put('R'.code.toByte())
        buffer.put('I'.code.toByte())
        buffer.put('F'.code.toByte())
        buffer.put('F'.code.toByte())
        buffer.putInt(36 + dataSize)
        buffer.put('W'.code.toByte())
        buffer.put('A'.code.toByte())
        buffer.put('V'.code.toByte())
        buffer.put('E'.code.toByte())

        // fmt subchunk
        buffer.put('f'.code.toByte())
        buffer.put('m'.code.toByte())
        buffer.put('t'.code.toByte())
        buffer.put(' '.code.toByte())
        buffer.putInt(16) // PCM fmt chunk size
        buffer.putShort(1) // AudioFormat = 1 (PCM)
        buffer.putShort(channels.toShort())
        buffer.putInt(sampleRateHz)
        buffer.putInt(byteRate)
        buffer.putShort(blockAlign.toShort())
        buffer.putShort(bitsPerSample.toShort())

        // data subchunk
        buffer.put('d'.code.toByte())
        buffer.put('a'.code.toByte())
        buffer.put('t'.code.toByte())
        buffer.put('a'.code.toByte())
        buffer.putInt(dataSize)

        for (sample in samples) {
            buffer.putShort(sample)
        }
        return buffer.array()
    }

    fun computeCrc32(bytes: ByteArray): Long {
        val crc = CRC32()
        crc.update(bytes)
        return crc.value
    }
}

class AndroidAudioProcessor(
    private val context: Context,
    private val dispatchers: DispatchersProvider
) : AudioProcessor {

    override suspend fun extractMetadata(uri: Uri): AppResult<AudioMetadata> =
        withContext(dispatchers.io) {
            val displayName = resolveDisplayName(uri)
            val contentMime = context.contentResolver.getType(uri)

            var durationMs = 0L
            var sampleRateHz = DEFAULT_SAMPLE_RATE_HZ
            var channels = DEFAULT_CHANNELS
            var mimeType = contentMime ?: "audio/*"

            val retriever = MediaMetadataRetriever()
            try {
                retriever.setDataSource(context, uri)
                retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION)
                    ?.toLongOrNull()
                    ?.takeIf { it > 0L }
                    ?.let { durationMs = it }
                retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_SAMPLERATE)
                    ?.toIntOrNull()
                    ?.takeIf { it > 0 }
                    ?.let { sampleRateHz = it }
                retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_MIMETYPE)
                    ?.takeIf { it.isNotBlank() }
                    ?.let { mimeType = it }
            } catch (_: Throwable) {
                // Fall through to MediaExtractor / WAV parser fallback
            } finally {
                runCatching { retriever.release() }
            }

            val extractor = MediaExtractor()
            try {
                extractor.setDataSource(context, uri, null)
                val audioTrackIndex = findAudioTrackIndex(extractor)
                if (audioTrackIndex >= 0) {
                    val format = extractor.getTrackFormat(audioTrackIndex)
                    if (format.containsKey(MediaFormat.KEY_SAMPLE_RATE)) {
                        format.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                            .takeIf { it > 0 }
                            ?.let { sampleRateHz = it }
                    }
                    if (format.containsKey(MediaFormat.KEY_CHANNEL_COUNT)) {
                        format.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
                            .takeIf { it > 0 }
                            ?.let { channels = it }
                    }
                    if (durationMs <= 0L && format.containsKey(MediaFormat.KEY_DURATION)) {
                        val durationUs = format.getLong(MediaFormat.KEY_DURATION)
                        if (durationUs > 0L) {
                            durationMs = durationUs / 1000L
                        }
                    }
                    if (format.containsKey(MediaFormat.KEY_MIME)) {
                        format.getString(MediaFormat.KEY_MIME)
                            ?.takeIf { it.isNotBlank() }
                            ?.let { mimeType = it }
                    }
                }
            } catch (_: Throwable) {
                // Fall through to WAV fallback if needed
            } finally {
                runCatching { extractor.release() }
            }

            if (durationMs <= 0L) {
                val wavFallback = tryParseWavStream(uri)
                if (wavFallback != null) {
                    durationMs = wavFallback.durationMs
                    sampleRateHz = wavFallback.sampleRateHz
                    channels = wavFallback.channels
                    mimeType = "audio/wav"
                }
            }

            if (durationMs <= 0L) {
                return@withContext AppResult.Error(AppError.MediaProcessError("无法读取音频时长或格式不受支持"))
            }

            AppResult.Success(
                AudioMetadata(
                    displayName = displayName,
                    durationMs = durationMs,
                    sampleRateHz = sampleRateHz,
                    channels = channels,
                    mimeType = mimeType
                )
            )
        }

    override suspend fun processAudio(
        uri: Uri,
        trimRange: TrimRange,
        targetSpec: AudioSpec
    ): AppResult<ProcessedAudio> = withContext(dispatchers.io) {
        if (trimRange.startMs < 0L || trimRange.endMs <= trimRange.startMs) {
            return@withContext AppResult.Error(AppError.ValidationError("裁剪区间无效"))
        }
        if (targetSpec.sampleRateHz <= 0 || targetSpec.channels <= 0) {
            return@withContext AppResult.Error(AppError.ValidationError("目标音频规格无效"))
        }

        try {
            val decoded = decodeTrimmedPcm(uri, trimRange)
            if (decoded.samples.isEmpty()) {
                return@withContext AppResult.Error(AppError.MediaProcessError("裁剪区间内无有效音频数据"))
            }

            val channelAdjusted = when {
                targetSpec.channels == 1 && decoded.channels > 1 -> {
                    PcmWavCodec.downmixToMono(decoded.samples, decoded.channels)
                }
                targetSpec.channels == 1 -> decoded.samples
                decoded.channels == targetSpec.channels -> decoded.samples
                else -> {
                    // Convert to mono first, then duplicate across target channels
                    val mono = PcmWavCodec.downmixToMono(decoded.samples, decoded.channels)
                    ShortArray(mono.size * targetSpec.channels) { idx ->
                        mono[idx / targetSpec.channels]
                    }
                }
            }

            val resampled = if (targetSpec.channels == 1) {
                PcmWavCodec.resampleLinear(channelAdjusted, decoded.sampleRateHz, targetSpec.sampleRateHz)
            } else {
                resampleInterleaved(channelAdjusted, decoded.sampleRateHz, targetSpec.sampleRateHz, targetSpec.channels)
            }

            val wavBytes = PcmWavCodec.encodeWav(
                samples = resampled,
                sampleRateHz = targetSpec.sampleRateHz,
                channels = targetSpec.channels,
                bitsPerSample = 16
            )

            val totalFrames = resampled.size.toLong() / targetSpec.channels.toLong()
            val actualDurationMs = (totalFrames * 1000L) / targetSpec.sampleRateHz.toLong()
            val crc32 = PcmWavCodec.computeCrc32(wavBytes)

            AppResult.Success(
                ProcessedAudio(
                    encodedBytes = wavBytes,
                    durationMs = actualDurationMs,
                    sampleRateHz = targetSpec.sampleRateHz,
                    channels = targetSpec.channels,
                    bitsPerSample = 16,
                    crc32 = crc32
                )
            )
        } catch (t: Throwable) {
            AppResult.Error(AppError.MediaProcessError("音频处理失败: ${t.message ?: "未知错误"}", t))
        }
    }

    override fun validateAudio(
        audio: ProcessedAudio,
        targetSpec: AudioSpec,
        availableStorageBytes: Long
    ): AppResult<Unit> {
        if (audio.durationMs <= 0L) {
            return AppResult.Error(AppError.ValidationError("音频时长必须大于 0"))
        }
        if (audio.durationMs > targetSpec.maxDurationMs) {
            return AppResult.Error(
                AppError.ValidationError(
                    "音频时长超限：当前 ${audio.durationMs}ms，最大允许 ${targetSpec.maxDurationMs}ms"
                )
            )
        }
        if (audio.sizeBytes <= 0) {
            return AppResult.Error(AppError.ValidationError("音频编码数据为空"))
        }
        if (audio.sizeBytes > targetSpec.maxBytes) {
            return AppResult.Error(
                AppError.ValidationError(
                    "音频体积超限：当前 ${audio.sizeBytes} 字节，最大允许 ${targetSpec.maxBytes} 字节"
                )
            )
        }
        if (audio.sizeBytes.toLong() > availableStorageBytes) {
            return AppResult.Error(
                AppError.InsufficientStorage(
                    requiredBytes = audio.sizeBytes.toLong(),
                    availableBytes = availableStorageBytes
                )
            )
        }
        return AppResult.Success(Unit)
    }

    private fun decodeTrimmedPcm(uri: Uri, trimRange: TrimRange): PcmWavCodec.DecodedWav {
        // Fast-path for standard PCM WAV streams (avoids hardware codec quirks)
        val wavDirect = tryParseWavStream(uri)
        if (wavDirect != null) {
            val trimmed = PcmWavCodec.trimPcm(
                samples = wavDirect.samples,
                sampleRateHz = wavDirect.sampleRateHz,
                channels = wavDirect.channels,
                startMs = trimRange.startMs,
                endMs = trimRange.endMs
            )
            return wavDirect.copy(samples = trimmed)
        }

        // General Android MediaExtractor + MediaCodec decode path
        return decodeWithMediaCodec(uri, trimRange)
    }

    private fun tryParseWavStream(uri: Uri): PcmWavCodec.DecodedWav? {
        return try {
            val bytes = context.contentResolver.openInputStream(uri)?.use { stream ->
                val header = ByteArray(12)
                val read = stream.read(header)
                if (read < 12 || !PcmWavCodec.isWavHeader(header)) {
                    return null
                }
                val out = ByteArrayOutputStream()
                out.write(header, 0, read)
                val buffer = ByteArray(WAV_READ_BUFFER_SIZE)
                var totalBytes = read
                while (true) {
                    val count = stream.read(buffer)
                    if (count <= 0) break
                    totalBytes += count
                    if (totalBytes > MAX_DIRECT_WAV_BYTES) {
                        return null
                    }
                    out.write(buffer, 0, count)
                }
                out.toByteArray()
            } ?: return null
            PcmWavCodec.parseWav(bytes)
        } catch (_: Throwable) {
            null
        }
    }

    private fun decodeWithMediaCodec(uri: Uri, trimRange: TrimRange): PcmWavCodec.DecodedWav {
        val extractor = MediaExtractor()
        var codec: MediaCodec? = null
        try {
            extractor.setDataSource(context, uri, null)
            val trackIndex = findAudioTrackIndex(extractor)
            require(trackIndex >= 0) { "未找到音频轨道" }

            extractor.selectTrack(trackIndex)
            val inputFormat = extractor.getTrackFormat(trackIndex)
            val mime = inputFormat.getString(MediaFormat.KEY_MIME)
                ?: throw IllegalArgumentException("无法识别音频 MIME 类型")

            var sampleRateHz = if (inputFormat.containsKey(MediaFormat.KEY_SAMPLE_RATE)) {
                inputFormat.getInteger(MediaFormat.KEY_SAMPLE_RATE)
            } else {
                DEFAULT_SAMPLE_RATE_HZ
            }
            var channels = if (inputFormat.containsKey(MediaFormat.KEY_CHANNEL_COUNT)) {
                inputFormat.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
            } else {
                DEFAULT_CHANNELS
            }

            val startUs = trimRange.startMs * 1000L
            val endUs = trimRange.endMs * 1000L
            if (startUs > 0L) {
                extractor.seekTo(startUs, MediaExtractor.SEEK_TO_PREVIOUS_SYNC)
            }

            codec = MediaCodec.createDecoderByType(mime)
            codec.configure(inputFormat, null, null, 0)
            codec.start()

            val bufferInfo = MediaCodec.BufferInfo()
            val collector = ShortBufferCollector()
            var inputDone = false
            var outputDone = false
            var idleIterations = 0

            while (!outputDone && idleIterations < MAX_IDLE_ITERATIONS) {
                if (!inputDone) {
                    val inputIndex = codec.dequeueInputBuffer(CODEC_TIMEOUT_US)
                    if (inputIndex >= 0) {
                        val inputBuffer = codec.getInputBuffer(inputIndex)
                        val sampleSize = if (inputBuffer != null) {
                            extractor.readSampleData(inputBuffer, 0)
                        } else {
                            -1
                        }
                        if (sampleSize < 0) {
                            codec.queueInputBuffer(
                                inputIndex,
                                0,
                                0,
                                0L,
                                MediaCodec.BUFFER_FLAG_END_OF_STREAM
                            )
                            inputDone = true
                        } else {
                            val ptsUs = extractor.sampleTime
                            codec.queueInputBuffer(inputIndex, 0, sampleSize, ptsUs, 0)
                            extractor.advance()
                            if (ptsUs > endUs + CODEC_PREROLL_GUARD_US) {
                                inputDone = true
                            }
                        }
                    }
                }

                val outputIndex = codec.dequeueOutputBuffer(bufferInfo, CODEC_TIMEOUT_US)
                when {
                    outputIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                        val outFormat = codec.outputFormat
                        if (outFormat.containsKey(MediaFormat.KEY_SAMPLE_RATE)) {
                            sampleRateHz = outFormat.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                        }
                        if (outFormat.containsKey(MediaFormat.KEY_CHANNEL_COUNT)) {
                            channels = outFormat.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
                        }
                        idleIterations = 0
                    }
                    outputIndex == MediaCodec.INFO_TRY_AGAIN_LATER -> {
                        idleIterations++
                    }
                    outputIndex >= 0 -> {
                        idleIterations = 0
                        val outBuffer = codec.getOutputBuffer(outputIndex)
                        if (outBuffer != null && bufferInfo.size > 0) {
                            outBuffer.position(bufferInfo.offset)
                            outBuffer.limit(bufferInfo.offset + bufferInfo.size)
                            val chunkBytes = ByteArray(bufferInfo.size)
                            outBuffer.get(chunkBytes)

                            val sampleCount = chunkBytes.size / 2
                            val frameCount = sampleCount / channels.coerceAtLeast(1)
                            val frameDurationUs = if (sampleRateHz > 0) {
                                (frameCount * 1_000_000L) / sampleRateHz
                            } else {
                                0L
                            }
                            val chunkStartUs = bufferInfo.presentationTimeUs
                            val chunkEndUs = chunkStartUs + frameDurationUs

                            if (chunkEndUs > startUs && chunkStartUs < endUs && frameCount > 0) {
                                val skipFrames = if (chunkStartUs < startUs) {
                                    (((startUs - chunkStartUs) * sampleRateHz) / 1_000_000L)
                                        .toInt()
                                        .coerceIn(0, frameCount)
                                } else {
                                    0
                                }
                                val keepEndFrame = if (chunkEndUs > endUs) {
                                    (((endUs - chunkStartUs) * sampleRateHz) / 1_000_000L)
                                        .toInt()
                                        .coerceIn(skipFrames, frameCount)
                                } else {
                                    frameCount
                                }

                                val shortBuf = ByteBuffer.wrap(chunkBytes)
                                    .order(ByteOrder.LITTLE_ENDIAN)
                                    .asShortBuffer()
                                val startSampleIdx = skipFrames * channels
                                val endSampleIdx = (keepEndFrame * channels).coerceAtMost(sampleCount)
                                for (i in startSampleIdx until endSampleIdx) {
                                    collector.append(shortBuf.get(i))
                                }
                            }

                            if (chunkStartUs >= endUs) {
                                outputDone = true
                            }
                        }

                        codec.releaseOutputBuffer(outputIndex, false)
                        if ((bufferInfo.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                            outputDone = true
                        }
                    }
                }
            }

            return PcmWavCodec.DecodedWav(
                samples = collector.toShortArray(),
                sampleRateHz = sampleRateHz,
                channels = channels,
                bitsPerSample = 16
            )
        } finally {
            runCatching { codec?.stop() }
            runCatching { codec?.release() }
            runCatching { extractor.release() }
        }
    }

    private fun resampleInterleaved(
        interleaved: ShortArray,
        sourceRateHz: Int,
        targetRateHz: Int,
        channels: Int
    ): ShortArray {
        if (channels <= 1) {
            return PcmWavCodec.resampleLinear(interleaved, sourceRateHz, targetRateHz)
        }
        val frameCount = interleaved.size / channels
        val perChannel = Array(channels) { ch ->
            ShortArray(frameCount) { frame -> interleaved[frame * channels + ch] }
        }
        val resampledChannels = Array(channels) { ch ->
            PcmWavCodec.resampleLinear(perChannel[ch], sourceRateHz, targetRateHz)
        }
        val outFrames = resampledChannels[0].size
        return ShortArray(outFrames * channels) { idx ->
            resampledChannels[idx % channels][idx / channels]
        }
    }

    private fun findAudioTrackIndex(extractor: MediaExtractor): Int {
        for (i in 0 until extractor.trackCount) {
            val format = extractor.getTrackFormat(i)
            val mime = format.getString(MediaFormat.KEY_MIME) ?: continue
            if (mime.startsWith("audio/")) {
                return i
            }
        }
        return -1
    }

    private fun resolveDisplayName(uri: Uri): String {
        runCatching {
            context.contentResolver.query(
                uri,
                arrayOf(OpenableColumns.DISPLAY_NAME),
                null,
                null,
                null
            )?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) {
                        val name = cursor.getString(idx)
                        if (!name.isNullOrBlank()) return name
                    }
                }
            }
        }
        return uri.lastPathSegment?.substringAfterLast('/')?.takeIf { it.isNotBlank() } ?: "audio"
    }

    private class ShortBufferCollector(initialCapacity: Int = 16_384) {
        private var data = ShortArray(initialCapacity)
        private var size = 0

        fun append(value: Short) {
            if (size == data.size) {
                data = data.copyOf(data.size * 2)
            }
            data[size++] = value
        }

        fun toShortArray(): ShortArray = data.copyOf(size)
    }

    companion object {
        private const val DEFAULT_SAMPLE_RATE_HZ = 44_100
        private const val DEFAULT_CHANNELS = 1
        private const val CODEC_TIMEOUT_US = 10_000L
        private const val CODEC_PREROLL_GUARD_US = 500_000L
        private const val MAX_IDLE_ITERATIONS = 500
        private const val MAX_DIRECT_WAV_BYTES = 16 * 1024 * 1024
        private const val WAV_READ_BUFFER_SIZE = 8 * 1024
    }
}
