import com.smartwatercoaster.app.media.ResourcePackageCodec
import com.smartwatercoaster.app.core.model.ImageFormat
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Runs the actual Android packaging implementation on the JVM, then exports bytes for the C validator. */
fun main(args: Array<String>) {
    val output = File(args[0]).apply { mkdirs() }
    for (i in 0..3) {
        val spec = ResourcePackageCodec.imageSpec(i)
        check(spec.format == if (i == 0) ImageFormat.RGB565 else ImageFormat.RGB888)
        val bytes = ResourcePackageCodec.image(i, ByteArray(spec.maxBytes - 128) { (it % 251).toByte() })
        checkPackage(bytes, i + 1)
        File(output, "image_$i.bin").writeBytes(bytes)
    }
    for (i in 0..9) {
        val spec = ResourcePackageCodec.audioSpec(i)
        check(spec.sampleRateHz == 22050 && spec.maxDurationMs in 5000L..12000L)
        val pcmLength = 22050 * 2
        val wav = ByteBuffer.allocate(44 + pcmLength).order(ByteOrder.LITTLE_ENDIAN)
        wav.put("RIFF".toByteArray()).putInt(36 + pcmLength).put("WAVEfmt ".toByteArray())
        wav.putInt(16).putShort(1).putShort(1).putInt(22050).putInt(44100).putShort(2).putShort(16)
        wav.put("data".toByteArray()).putInt(pcmLength)
        val bytes = ResourcePackageCodec.audio(i, wav.array())
        checkPackage(bytes, i + 11)
        File(output, "voice_$i.bin").writeBytes(bytes)
    }
    check(runCatching { ResourcePackageCodec.image(1, ByteArray(160 * 140 * 2)) }.isFailure)
    check(runCatching { ResourcePackageCodec.audio(0, ByteArray(100)) }.isFailure)
    check(runCatching { ResourcePackageCodec.imageSpec(4) }.isFailure)
    println("Android CUP1: 14 actual slot packages exported; CRC, byte order and invalid input checks passed")
}

private fun checkPackage(bytes: ByteArray, slot: Int) {
    val b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
    check(String(bytes, 0, 4, Charsets.US_ASCII) == "CUP1")
    check(b.getShort(4).toInt() == 1 && b.getShort(8).toInt() == slot)
    check(b.getInt(20) == bytes.size - 128)
    check(b.getInt(24).toLong() and 0xffffffffL == ResourcePackageCodec.crc32(bytes.copyOfRange(128, bytes.size)))
    check((28 until 128).all { bytes[it] == 0.toByte() })
}
