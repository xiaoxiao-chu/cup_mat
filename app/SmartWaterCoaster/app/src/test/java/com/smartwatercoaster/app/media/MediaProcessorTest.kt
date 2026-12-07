package com.smartwatercoaster.app.media

import android.content.Context
import android.graphics.Bitmap
import androidx.test.core.app.ApplicationProvider
import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.common.DispatchersProvider
import com.smartwatercoaster.app.core.model.AudioSpec
import com.smartwatercoaster.app.core.model.ImageFormat
import com.smartwatercoaster.app.core.model.ImageSpec
import com.smartwatercoaster.app.media.audio.AndroidAudioProcessor
import com.smartwatercoaster.app.media.audio.PcmWavCodec
import com.smartwatercoaster.app.media.audio.ProcessedAudio
import com.smartwatercoaster.app.media.image.AndroidImageProcessor
import com.smartwatercoaster.app.media.image.ProcessedImage
import com.smartwatercoaster.app.media.image.encodeArgbToRgb565Le
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import kotlin.math.abs
import kotlin.math.sin

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34])
class MediaProcessorTest {

    private lateinit var context: Context
    private lateinit var imageProcessor: AndroidImageProcessor
    private lateinit var audioProcessor: AndroidAudioProcessor

    private val testDispatchers = object : DispatchersProvider {
        override val main: CoroutineDispatcher = Dispatchers.Unconfined
        override val io: CoroutineDispatcher = Dispatchers.Unconfined
        override val default: CoroutineDispatcher = Dispatchers.Unconfined
    }

    @Before
    fun setUp() {
        context = ApplicationProvider.getApplicationContext()
        imageProcessor = AndroidImageProcessor(context, testDispatchers)
        audioProcessor = AndroidAudioProcessor(context, testDispatchers)
    }

    // ==================== Image RGB565 Encoding ====================

    @Test
    fun encodeArgbToRgb565Le_producesExactLittleEndianBytesForPrimaryAndExtremes() {
        val pixels = intArrayOf(
            0xFFFF0000.toInt(), // Red   -> 0xF800 -> LE: 0x00, 0xF8
            0xFF00FF00.toInt(), // Green -> 0x07E0 -> LE: 0xE0, 0x07
            0xFF0000FF.toInt(), // Blue  -> 0x001F -> LE: 0x1F, 0x00
            0xFFFFFFFF.toInt(), // White -> 0xFFFF -> LE: 0xFF, 0xFF
            0xFF000000.toInt()  // Black -> 0x0000 -> LE: 0x00, 0x00
        )

        val expected = byteArrayOf(
            0x00.toByte(), 0xF8.toByte(),
            0xE0.toByte(), 0x07.toByte(),
            0x1F.toByte(), 0x00.toByte(),
            0xFF.toByte(), 0xFF.toByte(),
            0x00.toByte(), 0x00.toByte()
        )

        val actual = encodeArgbToRgb565Le(pixels)
        assertEquals(pixels.size * 2, actual.size)
        assertArrayEquals(expected, actual)
    }

    // ==================== Audio PCM / WAV Codec ====================

    @Test
    fun pcmWavCodec_downmixToMono_averagesStereoChannels() {
        val stereo = shortArrayOf(1000, 3000, -2000, -4000, 0, 1000)
        val mono = PcmWavCodec.downmixToMono(stereo, channels = 2)
        assertArrayEquals(shortArrayOf(2000, -3000, 500), mono)
    }

    @Test
    fun pcmWavCodec_resampleLinear_44100To16000_preservesLengthAndContinuity() {
        val sourceRate = 44_100
        val targetRate = 16_000
        // 1 second of 440 Hz sine wave
        val input = ShortArray(sourceRate) { i ->
            (sin(2.0 * Math.PI * 440.0 * i / sourceRate) * 16_000.0).toInt().toShort()
        }

        val output = PcmWavCodec.resampleLinear(input, sourceRateHz = sourceRate, targetRateHz = targetRate)
        assertEquals(targetRate, output.size)

        // Verify smooth continuity (adjacent sample step for 440 Hz at 16 kHz is bounded)
        val maxExpectedDelta = (2.0 * Math.PI * 440.0 / targetRate * 16_000.0).toInt() + 100
        for (i in 1 until output.size) {
            val delta = abs(output[i].toInt() - output[i - 1].toInt())
            assertTrue("Discontinuity at sample $i: delta=$delta", delta <= maxExpectedDelta)
        }
    }

    @Test
    fun pcmWavCodec_encodeAndParseWav_roundtripPreservesHeaderAndSamples() {
        val samples = shortArrayOf(0, 1234, -5678, Short.MAX_VALUE, Short.MIN_VALUE, 42)
        val wavBytes = PcmWavCodec.encodeWav(
            samples = samples,
            sampleRateHz = 16_000,
            channels = 1,
            bitsPerSample = 16
        )

        assertEquals(44 + samples.size * 2, wavBytes.size)
        assertTrue(PcmWavCodec.isWavHeader(wavBytes))
        assertEquals("RIFF", String(wavBytes, 0, 4, Charsets.US_ASCII))
        assertEquals("WAVE", String(wavBytes, 8, 4, Charsets.US_ASCII))

        val decoded = PcmWavCodec.parseWav(wavBytes)
        assertEquals(16_000, decoded.sampleRateHz)
        assertEquals(1, decoded.channels)
        assertEquals(16, decoded.bitsPerSample)
        assertArrayEquals(samples, decoded.samples)
    }

    @Test
    fun pcmWavCodec_trimPcm_extractsExactTimeWindow() {
        val sampleRate = 16_000
        // 2 seconds mono ramp
        val samples = ShortArray(sampleRate * 2) { i -> (i % 10_000).toShort() }

        val trimmed = PcmWavCodec.trimPcm(
            samples = samples,
            sampleRateHz = sampleRate,
            channels = 1,
            startMs = 500L,
            endMs = 1_500L
        )

        assertEquals(sampleRate, trimmed.size)
        assertEquals(samples[8_000], trimmed[0])
        assertEquals(samples[23_999], trimmed.last())
    }

    // ==================== Image & Audio Validation Logic ====================

    @Test
    fun validateImage_enforcesSpecSizeAndAvailableStorage() {
        val spec = ImageSpec(widthPx = 240, heightPx = 240, format = ImageFormat.RGB565, maxBytes = 10_000)
        val bitmap = Bitmap.createBitmap(240, 240, Bitmap.Config.ARGB_8888)

        val validImage = ProcessedImage(
            previewBitmap = bitmap,
            encodedBytes = ByteArray(8_000),
            widthPx = 240,
            heightPx = 240,
            crc32 = 123L
        )
        assertTrue(imageProcessor.validateImage(validImage, spec, availableStorageBytes = 50_000L) is AppResult.Success)

        val oversizedImage = validImage.copy(encodedBytes = ByteArray(12_000))
        val sizeResult = imageProcessor.validateImage(oversizedImage, spec, availableStorageBytes = 50_000L)
        assertTrue(sizeResult is AppResult.Error)
        assertTrue((sizeResult as AppResult.Error).error is AppError.ValidationError)

        val storageResult = imageProcessor.validateImage(validImage, spec, availableStorageBytes = 4_000L)
        assertTrue(storageResult is AppResult.Error)
        assertTrue((storageResult as AppResult.Error).error is AppError.InsufficientStorage)
    }

    @Test
    fun validateAudio_enforcesDurationMaxBytesAndAvailableStorage() {
        val spec = AudioSpec(
            sampleRateHz = 16_000,
            bitsPerSample = 16,
            channels = 1,
            maxDurationMs = 10_000L,
            maxBytes = 100_000
        )

        val validAudio = ProcessedAudio(
            encodedBytes = ByteArray(32_000),
            durationMs = 2_000L,
            sampleRateHz = 16_000,
            channels = 1,
            bitsPerSample = 16,
            crc32 = 456L
        )
        assertTrue(audioProcessor.validateAudio(validAudio, spec, availableStorageBytes = 200_000L) is AppResult.Success)

        val tooLongAudio = validAudio.copy(durationMs = 12_000L)
        val durationResult = audioProcessor.validateAudio(tooLongAudio, spec, availableStorageBytes = 200_000L)
        assertTrue(durationResult is AppResult.Error)
        assertTrue((durationResult as AppResult.Error).error is AppError.ValidationError)

        val tooLargeAudio = validAudio.copy(encodedBytes = ByteArray(150_000))
        val maxBytesResult = audioProcessor.validateAudio(tooLargeAudio, spec, availableStorageBytes = 200_000L)
        assertTrue(maxBytesResult is AppResult.Error)
        assertTrue((maxBytesResult as AppResult.Error).error is AppError.ValidationError)

        val insufficientStorageResult = audioProcessor.validateAudio(validAudio, spec, availableStorageBytes = 16_000L)
        assertTrue(insufficientStorageResult is AppResult.Error)
        assertTrue((insufficientStorageResult as AppResult.Error).error is AppError.InsufficientStorage)
    }
}
