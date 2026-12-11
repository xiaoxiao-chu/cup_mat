package com.smartwatercoaster.app.media.image

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.media.ExifInterface
import android.net.Uri
import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.common.DispatchersProvider
import com.smartwatercoaster.app.core.model.ImageFormat
import com.smartwatercoaster.app.core.model.ImageSpec
import java.io.ByteArrayOutputStream
import java.util.zip.CRC32
import kotlinx.coroutines.withContext
import kotlin.math.max
import kotlin.math.roundToInt

/**
 * Pure JVM helper: converts ARGB_8888 pixels to 16-bit RGB565 little-endian raw bytes.
 * Output length is always `pixels.size * 2`.
 */
fun encodeArgbToRgb565Le(pixels: IntArray): ByteArray {
    val output = ByteArray(pixels.size * 2)
    var offset = 0
    for (argb in pixels) {
        val r = (argb ushr 16) and 0xFF
        val g = (argb ushr 8) and 0xFF
        val b = argb and 0xFF
        val rgb565 = ((r and 0xF8) shl 8) or ((g and 0xFC) shl 3) or (b ushr 3)
        output[offset++] = (rgb565 and 0xFF).toByte()
        output[offset++] = ((rgb565 ushr 8) and 0xFF).toByte()
    }
    return output
}

/**
 * Pure JVM helper: computes unsigned 32-bit CRC32 checksum as a non-negative [Long].
 */
fun computeCrc32(bytes: ByteArray): Long {
    val crc = CRC32()
    crc.update(bytes)
    return crc.value
}

class AndroidImageProcessor(
    private val context: Context,
    private val dispatchers: DispatchersProvider
) : ImageProcessor {

    override suspend fun loadPreview(uri: Uri, maxDimensionPx: Int): AppResult<Bitmap> =
        withContext(dispatchers.io) {
            if (maxDimensionPx <= 0) {
                return@withContext AppResult.Error(AppError.ValidationError("预览最大尺寸必须大于 0"))
            }
            try {
                val decoded = decodeSampledBitmap(uri, maxDimensionPx)
                    ?: return@withContext AppResult.Error(AppError.MediaProcessError("无法解码所选图片"))
                val oriented = applyExifOrientation(uri, decoded)
                val finalBitmap = scaleDownIfNeeded(oriented, maxDimensionPx)
                AppResult.Success(finalBitmap)
            } catch (t: Throwable) {
                AppResult.Error(AppError.MediaProcessError("加载图片预览失败: ${t.message ?: "未知错误"}", t))
            }
        }

    override suspend fun processImage(
        uri: Uri,
        cropRect: CropRect,
        targetSpec: ImageSpec
    ): AppResult<ProcessedImage> = withContext(dispatchers.io) {
        if (targetSpec.widthPx <= 0 || targetSpec.heightPx <= 0) {
            return@withContext AppResult.Error(AppError.ValidationError("目标图片尺寸无效"))
        }

        val left = cropRect.left.coerceIn(0f, 1f)
        val top = cropRect.top.coerceIn(0f, 1f)
        val right = cropRect.right.coerceIn(0f, 1f)
        val bottom = cropRect.bottom.coerceIn(0f, 1f)
        if (right <= left || bottom <= top) {
            return@withContext AppResult.Error(AppError.ValidationError("裁剪区域无效"))
        }

        var sourceBitmap: Bitmap? = null
        var croppedBitmap: Bitmap? = null
        var scaledBitmap: Bitmap? = null
        var previewBitmap: Bitmap? = null

        try {
            val maxDecodeDim = max(MAX_SOURCE_DECODE_DIMENSION, max(targetSpec.widthPx, targetSpec.heightPx) * 4)
            val decoded = decodeSampledBitmap(uri, maxDecodeDim)
                ?: return@withContext AppResult.Error(AppError.MediaProcessError("无法读取图片内容"))
            sourceBitmap = applyExifOrientation(uri, decoded)

            val srcWidth = sourceBitmap.width
            val srcHeight = sourceBitmap.height
            if (srcWidth <= 0 || srcHeight <= 0) {
                return@withContext AppResult.Error(AppError.MediaProcessError("图片尺寸无效"))
            }

            val cropX = (left * srcWidth).roundToInt().coerceIn(0, srcWidth - 1)
            val cropY = (top * srcHeight).roundToInt().coerceIn(0, srcHeight - 1)
            val cropW = ((right - left) * srcWidth).roundToInt()
                .coerceAtLeast(1)
                .coerceAtMost(srcWidth - cropX)
            val cropH = ((bottom - top) * srcHeight).roundToInt()
                .coerceAtLeast(1)
                .coerceAtMost(srcHeight - cropY)

            croppedBitmap = Bitmap.createBitmap(sourceBitmap, cropX, cropY, cropW, cropH)
            scaledBitmap = Bitmap.createScaledBitmap(
                croppedBitmap,
                targetSpec.widthPx,
                targetSpec.heightPx,
                true
            )

            val finalPreview: Bitmap = if (scaledBitmap.config == Bitmap.Config.ARGB_8888) {
                scaledBitmap
            } else {
                scaledBitmap.copy(Bitmap.Config.ARGB_8888, false) ?: scaledBitmap
            }
            previewBitmap = finalPreview

            val encodedBytes = encodeBitmap(finalPreview, targetSpec)
            val crc32 = computeCrc32(encodedBytes)

            AppResult.Success(
                ProcessedImage(
                    previewBitmap = finalPreview,
                    encodedBytes = encodedBytes,
                    widthPx = targetSpec.widthPx,
                    heightPx = targetSpec.heightPx,
                    crc32 = crc32
                )
            )
        } catch (t: Throwable) {
            AppResult.Error(AppError.MediaProcessError("图片处理失败: ${t.message ?: "未知错误"}", t))
        } finally {
            if (scaledBitmap != null && scaledBitmap !== previewBitmap && scaledBitmap !== croppedBitmap && scaledBitmap !== sourceBitmap) {
                scaledBitmap.recycle()
            }
            if (croppedBitmap != null && croppedBitmap !== previewBitmap && croppedBitmap !== sourceBitmap) {
                croppedBitmap.recycle()
            }
            if (sourceBitmap != null && sourceBitmap !== previewBitmap) {
                sourceBitmap.recycle()
            }
        }
    }

    override fun validateImage(
        image: ProcessedImage,
        targetSpec: ImageSpec,
        availableStorageBytes: Long
    ): AppResult<Unit> {
        if (image.widthPx != targetSpec.widthPx || image.heightPx != targetSpec.heightPx) {
            return AppResult.Error(
                AppError.ValidationError(
                    "图片分辨率不匹配：当前 ${image.widthPx}x${image.heightPx}，要求 ${targetSpec.widthPx}x${targetSpec.heightPx}"
                )
            )
        }
        if (image.sizeBytes <= 0) {
            return AppResult.Error(AppError.ValidationError("图片编码数据为空"))
        }
        if (image.sizeBytes > targetSpec.maxBytes) {
            return AppResult.Error(
                AppError.ValidationError(
                    "图片体积超限：当前 ${image.sizeBytes} 字节，最大允许 ${targetSpec.maxBytes} 字节"
                )
            )
        }
        if (image.sizeBytes.toLong() > availableStorageBytes) {
            return AppResult.Error(
                AppError.InsufficientStorage(
                    requiredBytes = image.sizeBytes.toLong(),
                    availableBytes = availableStorageBytes
                )
            )
        }
        return AppResult.Success(Unit)
    }

    private fun decodeSampledBitmap(uri: Uri, maxDimensionPx: Int): Bitmap? {
        val boundsOptions = BitmapFactory.Options().apply {
            inJustDecodeBounds = true
        }
        context.contentResolver.openInputStream(uri)?.use { stream ->
            BitmapFactory.decodeStream(stream, null, boundsOptions)
        } ?: return null

        val rawWidth = boundsOptions.outWidth
        val rawHeight = boundsOptions.outHeight
        if (rawWidth <= 0 || rawHeight <= 0) {
            return null
        }

        val decodeOptions = BitmapFactory.Options().apply {
            inSampleSize = calculateInSampleSize(rawWidth, rawHeight, maxDimensionPx)
            inPreferredConfig = Bitmap.Config.ARGB_8888
        }
        return context.contentResolver.openInputStream(uri)?.use { stream ->
            BitmapFactory.decodeStream(stream, null, decodeOptions)
        }
    }

    private fun applyExifOrientation(uri: Uri, bitmap: Bitmap): Bitmap {
        val orientation = try {
            context.contentResolver.openInputStream(uri)?.use { stream ->
                ExifInterface(stream).getAttributeInt(
                    ExifInterface.TAG_ORIENTATION,
                    ExifInterface.ORIENTATION_NORMAL
                )
            } ?: ExifInterface.ORIENTATION_NORMAL
        } catch (_: Throwable) {
            ExifInterface.ORIENTATION_NORMAL
        }

        val matrix = Matrix()
        when (orientation) {
            ExifInterface.ORIENTATION_ROTATE_90 -> matrix.postRotate(90f)
            ExifInterface.ORIENTATION_ROTATE_180 -> matrix.postRotate(180f)
            ExifInterface.ORIENTATION_ROTATE_270 -> matrix.postRotate(270f)
            ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> matrix.postScale(-1f, 1f)
            ExifInterface.ORIENTATION_FLIP_VERTICAL -> matrix.postScale(1f, -1f)
            ExifInterface.ORIENTATION_TRANSPOSE -> {
                matrix.postRotate(90f)
                matrix.postScale(-1f, 1f)
            }
            ExifInterface.ORIENTATION_TRANSVERSE -> {
                matrix.postRotate(270f)
                matrix.postScale(-1f, 1f)
            }
            else -> return bitmap
        }

        val transformed = Bitmap.createBitmap(bitmap, 0, 0, bitmap.width, bitmap.height, matrix, true)
        if (transformed !== bitmap) {
            bitmap.recycle()
        }
        return transformed
    }

    private fun scaleDownIfNeeded(bitmap: Bitmap, maxDimensionPx: Int): Bitmap {
        val largestSide = max(bitmap.width, bitmap.height)
        if (largestSide <= maxDimensionPx) {
            return bitmap
        }
        val scale = maxDimensionPx.toFloat() / largestSide.toFloat()
        val targetWidth = (bitmap.width * scale).roundToInt().coerceAtLeast(1)
        val targetHeight = (bitmap.height * scale).roundToInt().coerceAtLeast(1)
        val scaled = Bitmap.createScaledBitmap(bitmap, targetWidth, targetHeight, true)
        if (scaled !== bitmap) {
            bitmap.recycle()
        }
        return scaled
    }

    private fun encodeBitmap(bitmap: Bitmap, targetSpec: ImageSpec): ByteArray {
        return when (targetSpec.format) {
            ImageFormat.RGB565 -> {
                val pixels = IntArray(bitmap.width * bitmap.height)
                bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
                encodeArgbToRgb565Le(pixels)
            }
            ImageFormat.RGB888, ImageFormat.RGBA8888 -> {
                val pixels = IntArray(bitmap.width * bitmap.height)
                bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
                val channels = if (targetSpec.format == ImageFormat.RGBA8888) 4 else 3
                ByteArray(pixels.size * channels).also { out ->
                    pixels.forEachIndexed { i, argb ->
                        out[i * channels] = (argb ushr 16).toByte()
                        out[i * channels + 1] = (argb ushr 8).toByte()
                        out[i * channels + 2] = argb.toByte()
                        if (channels == 4) out[i * channels + 3] = (argb ushr 24).toByte()
                    }
                }
            }
            ImageFormat.JPEG -> {
                var quality = JPEG_INITIAL_QUALITY
                var encoded = compressBitmap(bitmap, Bitmap.CompressFormat.JPEG, quality)
                while (encoded.size > targetSpec.maxBytes && quality > JPEG_MIN_QUALITY) {
                    quality = (quality - JPEG_QUALITY_STEP).coerceAtLeast(JPEG_MIN_QUALITY)
                    encoded = compressBitmap(bitmap, Bitmap.CompressFormat.JPEG, quality)
                }
                encoded
            }
            ImageFormat.PNG -> {
                compressBitmap(bitmap, Bitmap.CompressFormat.PNG, 100)
            }
        }
    }

    private fun compressBitmap(bitmap: Bitmap, format: Bitmap.CompressFormat, quality: Int): ByteArray {
        val output = ByteArrayOutputStream()
        bitmap.compress(format, quality, output)
        return output.toByteArray()
    }

    companion object {
        private const val MAX_SOURCE_DECODE_DIMENSION = 2048
        private const val JPEG_INITIAL_QUALITY = 90
        private const val JPEG_MIN_QUALITY = 60
        private const val JPEG_QUALITY_STEP = 5

        fun encodeArgbToRgb565Le(pixels: IntArray): ByteArray =
            com.smartwatercoaster.app.media.image.encodeArgbToRgb565Le(pixels)

        fun computeCrc32(bytes: ByteArray): Long =
            com.smartwatercoaster.app.media.image.computeCrc32(bytes)

        fun calculateInSampleSize(rawWidth: Int, rawHeight: Int, maxDimensionPx: Int): Int {
            var inSampleSize = 1
            if (rawWidth > maxDimensionPx || rawHeight > maxDimensionPx) {
                val halfWidth = rawWidth / 2
                val halfHeight = rawHeight / 2
                while ((halfWidth / inSampleSize) >= maxDimensionPx ||
                    (halfHeight / inSampleSize) >= maxDimensionPx
                ) {
                    inSampleSize *= 2
                }
            }
            return inSampleSize.coerceAtLeast(1)
        }
    }
}
