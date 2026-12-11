package com.smartwatercoaster.app.media

import com.smartwatercoaster.app.core.model.AudioSpec
import com.smartwatercoaster.app.core.model.ImageFormat
import com.smartwatercoaster.app.core.model.ImageSpec
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

/** Shared CUP1 resource contract. BLE CRC covers this entire package; header CRC covers only payload. */
object ResourcePackageCodec {
    const val HEADER_SIZE = 128
    val audioNames = listOf("开机提示", "放下水杯", "倒计时到时", "拿起水杯", "晴天提醒", "雨天提醒", "饮水提醒", "早晨提醒", "午间提醒", "晚间提醒")
    private val audioSeconds = intArrayOf(8, 8, 5, 5, 8, 10, 10, 12, 12, 12)

    fun imageSpec(index: Int): ImageSpec {
        require(index in 0..3)
        return if (index == 0) ImageSpec(428, 142, ImageFormat.RGB565, 121680)
        else ImageSpec(160, 140, ImageFormat.RGB888, 67328)
    }

    fun audioSpec(index: Int): AudioSpec {
        require(index in 0..9)
        val seconds = audioSeconds[index]
        return AudioSpec(sampleRateHz = 22050, maxDurationMs = seconds * 1000L,
            maxBytes = HEADER_SIZE + 44 + seconds * 44100)
    }

    fun image(index: Int, pixels: ByteArray): ByteArray {
        val spec = imageSpec(index)
        require(pixels.size == spec.maxBytes - HEADER_SIZE) { "图片字节数与槽位规格不符" }
        return pack(index + 1, if (index == 0) 1 else 2, spec.widthPx, spec.heightPx, pixels)
    }

    fun audio(index: Int, wav: ByteArray): ByteArray {
        val spec = audioSpec(index)
        require(wav.size >= 44 && wav.size + HEADER_SIZE <= spec.maxBytes) { "语音超过槽位时长或文件不完整" }
        val b = ByteBuffer.wrap(wav).order(ByteOrder.LITTLE_ENDIAN)
        require(String(wav, 0, 4, Charsets.US_ASCII) == "RIFF" &&
            String(wav, 8, 4, Charsets.US_ASCII) == "WAVE") { "需要 PCM WAV 文件" }
        // AndroidAudioProcessor produces canonical PCM RIFF/fmt/data layout.
        require(b.getShort(20).toInt() == 1 && b.getShort(22).toInt() == 1 &&
            b.getInt(24) == 22050 && b.getShort(34).toInt() == 16 &&
            b.getInt(40) == wav.size - 44 && b.getInt(4) == wav.size - 8) { "语音参数或 WAV 长度错误" }
        return pack(index + 11, 4, 0, 0, wav, 1, 16, 22050)
    }

    data class Imported(val slotId: Int, val title: String)

    fun inspect(bytes: ByteArray): Imported {
        require(bytes.size >= HEADER_SIZE && bytes.size <= 2 * 1024 * 1024) { "资源文件大小无效" }
        val b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        require(String(bytes, 0, 4, Charsets.US_ASCII) == "CUP1" && b.getShort(4).toInt() == 1) { "请选择杯垫资源文件" }
        val slot = b.getShort(8).toInt() and 0xffff
        val type = b.getShort(6).toInt() and 0xffff
        val payload = bytes.copyOfRange(HEADER_SIZE, bytes.size)
        require(b.getInt(20) == payload.size && (b.getInt(24).toLong() and 0xffffffffL) == crc32(payload)) { "资源长度或校验值错误" }
        require((28 until HEADER_SIZE).all { bytes[it] == 0.toByte() }) { "资源头保留字段必须为零" }
        val title = when (slot) {
            in 1..4 -> {
                val expected = image(slot - 1, payload)
                require(expected.contentEquals(bytes)) { "图片规格与槽位不匹配" }
                "图片槽位 I$slot"
            }
            in 11..20 -> {
                require(audio(slot - 11, payload).contentEquals(bytes)) { "语音规格与槽位不匹配" }
                audioNames[slot - 11]
            }
            in 21..60 -> {
                require(type == 3 && b.getShort(10).toInt() == 32 && b.getShort(12).toInt() == 32 && payload.size == 4096) { "天气图标须为32×32 RGBA8888" }
                "天气图标 W${slot - 21}"
            }
            61 -> {
                require(type == 5 && bytes.size <= 2 * 1024 * 1024 && payload.size >= 8 &&
                    String(payload, 0, 4, Charsets.US_ASCII) == "CFN1") { "需要 CFN1 点阵字库" }
                val count = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN).getInt(4)
                require(count in 1..58000 && payload.size == 8 + count * 36) { "字库记录长度错误" }
                "中文字库"
            }
            else -> error("不支持导入此槽位；设备设置请在设置页修改")
        }
        return Imported(slot, title)
    }

    fun crc32(bytes: ByteArray): Long = CRC32().apply { update(bytes) }.value

    private fun pack(slot: Int, type: Int, width: Int, height: Int, payload: ByteArray,
                     channels: Int = 0, bits: Int = 0, sampleRate: Int = 0): ByteArray {
        val result = ByteBuffer.allocate(HEADER_SIZE + payload.size).order(ByteOrder.LITTLE_ENDIAN)
        result.put(byteArrayOf(0x43, 0x55, 0x50, 0x31))
        result.putShort(1).putShort(type.toShort()).putShort(slot.toShort())
        result.putShort(width.toShort()).putShort(height.toShort())
        result.put(channels.toByte()).put(bits.toByte()).putInt(sampleRate)
        result.putInt(payload.size).putInt(crc32(payload).toInt())
        result.position(HEADER_SIZE)
        result.put(payload)
        return result.array()
    }
}
