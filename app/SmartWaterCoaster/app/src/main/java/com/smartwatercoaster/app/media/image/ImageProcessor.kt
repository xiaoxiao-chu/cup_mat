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

    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is ProcessedImage) return false
        return previewBitmap == other.previewBitmap &&
            encodedBytes.contentEquals(other.encodedBytes) &&
            widthPx == other.widthPx &&
            heightPx == other.heightPx &&
            crc32 == other.crc32
    }

    override fun hashCode(): Int {
        var result = previewBitmap.hashCode()
        result = 31 * result + encodedBytes.contentHashCode()
        result = 31 * result + widthPx
        result = 31 * result + heightPx
        result = 31 * result + crc32.hashCode()
        return result
    }
}

interface ImageProcessor {
    suspend fun loadPreview(uri: Uri, maxDimensionPx: Int = 1024): AppResult<Bitmap>

    suspend fun processImage(
        uri: Uri,
        cropRect: CropRect,
        targetSpec: ImageSpec
    ): AppResult<ProcessedImage>

    fun validateImage(
        image: ProcessedImage,
        targetSpec: ImageSpec,
        availableStorageBytes: Long
    ): AppResult<Unit>
}
