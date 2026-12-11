package com.smartwatercoaster.app.core.ui.components

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.BluetoothDisabled
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.ErrorOutline
import androidx.compose.material.icons.rounded.GraphicEq
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.smartwatercoaster.app.core.model.ResourceType
import com.smartwatercoaster.app.core.model.UploadProgress
import com.smartwatercoaster.app.core.model.UploadState
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueLight
import com.smartwatercoaster.app.core.ui.theme.CoasterBluePrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterCardBorder
import com.smartwatercoaster.app.core.ui.theme.CoasterErrorContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterErrorRed
import com.smartwatercoaster.app.core.ui.theme.CoasterSuccessContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterSuccessGreen
import com.smartwatercoaster.app.core.ui.theme.CoasterSurfaceWhite
import com.smartwatercoaster.app.core.ui.theme.CoasterTextPrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterTextSecondary
import com.smartwatercoaster.app.core.ui.theme.CoasterWarningAmber
import com.smartwatercoaster.app.core.ui.theme.CoasterWarningContainer
import java.util.Locale

enum class StatusPillTone {
    Success,
    Primary,
    Neutral,
    Warning,
    Error
}

@Composable
fun CoasterCard(
    modifier: Modifier = Modifier,
    cornerRadius: Dp = 20.dp,
    contentPadding: PaddingValues = PaddingValues(18.dp),
    containerColor: Color = CoasterSurfaceWhite,
    borderColor: Color = CoasterCardBorder,
    content: @Composable ColumnScope.() -> Unit
) {
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = RoundedCornerShape(cornerRadius),
        color = containerColor,
        shadowElevation = 2.dp,
        border = BorderStroke(1.dp, borderColor)
    ) {
        Column(
            modifier = Modifier.padding(contentPadding),
            content = content
        )
    }
}

@Composable
fun CoasterPrimaryButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    isLoading: Boolean = false,
    leadingIcon: ImageVector? = null,
    containerColor: Color = CoasterBluePrimary
) {
    val isInteractive = enabled && !isLoading
    val shape = RoundedCornerShape(16.dp)
    val gradientBrush = if (isInteractive && containerColor == CoasterBluePrimary) {
        Brush.horizontalGradient(listOf(CoasterBluePrimary, CoasterBlueLight))
    } else if (isInteractive) {
        Brush.horizontalGradient(listOf(containerColor, containerColor))
    } else {
        Brush.horizontalGradient(listOf(Color(0xFFB8C7E8), Color(0xFFC5D2EE)))
    }

    Button(
        onClick = onClick,
        enabled = isInteractive,
        modifier = modifier
            .fillMaxWidth()
            .height(52.dp)
            .clip(shape)
            .background(gradientBrush),
        shape = shape,
        colors = ButtonDefaults.buttonColors(
            containerColor = Color.Transparent,
            contentColor = Color.White,
            disabledContainerColor = Color.Transparent,
            disabledContentColor = Color.White.copy(alpha = 0.85f)
        ),
        contentPadding = PaddingValues(horizontal = 20.dp, vertical = 12.dp),
        elevation = ButtonDefaults.buttonElevation(
            defaultElevation = 0.dp,
            pressedElevation = 0.dp,
            disabledElevation = 0.dp
        )
    ) {
        if (isLoading) {
            CircularProgressIndicator(
                modifier = Modifier.size(20.dp),
                color = Color.White,
                strokeWidth = 2.2.dp
            )
            Spacer(modifier = Modifier.width(10.dp))
        } else if (leadingIcon != null) {
            Icon(
                imageVector = leadingIcon,
                contentDescription = null,
                modifier = Modifier.size(18.dp)
            )
            Spacer(modifier = Modifier.width(8.dp))
        }
        Text(
            text = text,
            style = MaterialTheme.typography.titleMedium.copy(
                fontWeight = FontWeight.SemiBold,
                color = Color.White
            )
        )
    }
}

@Composable
fun CoasterOutlinedButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    isLoading: Boolean = false,
    leadingIcon: ImageVector? = null,
    contentColor: Color = CoasterBluePrimary,
    borderColor: Color = CoasterCardBorder
) {
    OutlinedButton(
        onClick = onClick,
        enabled = enabled && !isLoading,
        modifier = modifier
            .fillMaxWidth()
            .height(48.dp),
        shape = RoundedCornerShape(14.dp),
        border = BorderStroke(1.dp, if (enabled) borderColor else borderColor.copy(alpha = 0.5f)),
        colors = ButtonDefaults.outlinedButtonColors(
            containerColor = CoasterSurfaceWhite,
            contentColor = contentColor,
            disabledContentColor = CoasterTextSecondary
        ),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 10.dp)
    ) {
        if (isLoading) {
            CircularProgressIndicator(
                modifier = Modifier.size(18.dp),
                color = contentColor,
                strokeWidth = 2.dp
            )
            Spacer(modifier = Modifier.width(8.dp))
        } else if (leadingIcon != null) {
            Icon(
                imageVector = leadingIcon,
                contentDescription = null,
                modifier = Modifier.size(18.dp)
            )
            Spacer(modifier = Modifier.width(6.dp))
        }
        Text(
            text = text,
            style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold)
        )
    }
}

@Composable
fun StatusPill(
    text: String,
    tone: StatusPillTone,
    modifier: Modifier = Modifier,
    icon: ImageVector? = null
) {
    val (bgColor, fgColor) = when (tone) {
        StatusPillTone.Success -> CoasterSuccessContainer to CoasterSuccessGreen
        StatusPillTone.Primary -> CoasterBlueContainer to CoasterBluePrimary
        StatusPillTone.Neutral -> Color(0xFFF0F3FA) to CoasterTextSecondary
        StatusPillTone.Warning -> CoasterWarningContainer to CoasterWarningAmber
        StatusPillTone.Error -> CoasterErrorContainer to CoasterErrorRed
    }

    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(999.dp),
        color = bgColor
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            if (icon != null) {
                Icon(
                    imageVector = icon,
                    contentDescription = null,
                    tint = fgColor,
                    modifier = Modifier.size(14.dp)
                )
            }
            Text(
                text = text,
                style = MaterialTheme.typography.labelMedium.copy(
                    color = fgColor,
                    fontWeight = FontWeight.SemiBold
                ),
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@Composable
fun DisconnectedGuideCard(
    onGoToDevice: () -> Unit,
    modifier: Modifier = Modifier,
    title: String = "尚未连接智能水杯垫",
    description: String = "请先在设备连接页扫描并连接杯垫，连接后即可同步配置与管理资源。"
) {
    CoasterCard(
        modifier = modifier,
        contentPadding = PaddingValues(horizontal = 24.dp, vertical = 32.dp)
    ) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Box(
                modifier = Modifier
                    .size(64.dp)
                    .clip(CircleShape)
                    .background(CoasterBlueContainer),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = Icons.Rounded.BluetoothDisabled,
                    contentDescription = null,
                    tint = CoasterBluePrimary,
                    modifier = Modifier.size(30.dp)
                )
            }
            Spacer(modifier = Modifier.height(16.dp))
            Text(
                text = title,
                style = MaterialTheme.typography.titleLarge,
                textAlign = TextAlign.Center
            )
            Spacer(modifier = Modifier.height(8.dp))
            Text(
                text = description,
                style = MaterialTheme.typography.bodyMedium,
                textAlign = TextAlign.Center
            )
            Spacer(modifier = Modifier.height(22.dp))
            CoasterPrimaryButton(
                text = "前往设备页连接",
                onClick = onGoToDevice
            )
        }
    }
}

@Composable
fun FeedbackBanner(
    message: String,
    isError: Boolean,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier
) {
    val bgColor = if (isError) CoasterErrorContainer else CoasterSuccessContainer
    val fgColor = if (isError) CoasterErrorRed else CoasterSuccessGreen
    val icon = if (isError) Icons.Rounded.ErrorOutline else Icons.Rounded.CheckCircle

    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = RoundedCornerShape(14.dp),
        color = bgColor,
        border = BorderStroke(1.dp, fgColor.copy(alpha = 0.22f))
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 14.dp, top = 10.dp, bottom = 10.dp, end = 6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = fgColor,
                modifier = Modifier.size(20.dp)
            )
            Spacer(modifier = Modifier.width(10.dp))
            Text(
                text = message,
                style = MaterialTheme.typography.bodyMedium.copy(
                    color = fgColor,
                    fontWeight = FontWeight.Medium
                ),
                modifier = Modifier.weight(1f)
            )
            IconButton(
                onClick = onDismiss,
                modifier = Modifier.size(32.dp)
            ) {
                Icon(
                    imageVector = Icons.Rounded.Close,
                    contentDescription = "关闭提示",
                    tint = fgColor,
                    modifier = Modifier.size(16.dp)
                )
            }
        }
    }
}

@Composable
fun UploadProgressCard(
    progress: UploadProgress,
    onCancel: () -> Unit,
    onDismiss: () -> Unit,
    modifier: Modifier = Modifier
) {
    val isFinished = progress.state in setOf(
        UploadState.SUCCESS,
        UploadState.FAILED,
        UploadState.CANCELLED
    )
    val isError = progress.state == UploadState.FAILED
    val isSuccess = progress.state == UploadState.SUCCESS

    val iconVector = when (progress.resourceType) {
        ResourceType.AUDIO -> Icons.Rounded.GraphicEq
        else -> Icons.Rounded.Image
    }
    val accentColor = when {
        isError -> CoasterErrorRed
        isSuccess -> CoasterSuccessGreen
        else -> CoasterBluePrimary
    }
    val iconBgColor = when {
        isError -> CoasterErrorContainer
        isSuccess -> CoasterSuccessContainer
        else -> CoasterBlueContainer
    }
    val slotLabel = when (progress.resourceType) {
        ResourceType.IMAGE -> progress.slotIndex?.let { "图片槽位 #${it + 1}" } ?: "图片资源"
        ResourceType.AUDIO -> progress.slotIndex?.let { "音频槽位 #${it + 1}" } ?: "音频资源"
        ResourceType.RESOURCE -> progress.displayName.ifBlank { "资源导入" }
        null -> "资源上传"
    }
    val stateLabel = uploadStateLabel(progress.state)

    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = RoundedCornerShape(20.dp),
        color = CoasterSurfaceWhite,
        shadowElevation = 6.dp,
        border = BorderStroke(1.dp, CoasterCardBorder)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(16.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Box(
                    modifier = Modifier
                        .size(44.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(iconBgColor),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        imageVector = iconVector,
                        contentDescription = null,
                        tint = accentColor,
                        modifier = Modifier.size(22.dp)
                    )
                }

                Spacer(modifier = Modifier.width(12.dp))

                Column(modifier = Modifier.weight(1f)) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(6.dp)
                    ) {
                        Text(
                            text = progress.displayName.ifBlank { slotLabel },
                            style = MaterialTheme.typography.titleMedium,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                        Text(
                            text = slotLabel,
                            style = MaterialTheme.typography.labelMedium.copy(
                                color = CoasterTextSecondary
                            ),
                            maxLines = 1
                        )
                    }
                    Spacer(modifier = Modifier.height(2.dp))
                    val subtitle = when {
                        progress.state == UploadState.TRANSFERRING ->
                            "$stateLabel ${progress.progressPercent}% · ${formatBytes(progress.bytesSent.toLong())} / ${formatBytes(progress.totalBytes.toLong())}"
                        progress.state == UploadState.FAILED ->
                            progress.error?.message ?: progress.statusMessage.ifBlank { stateLabel }
                        progress.totalBytes > 0 ->
                            "$stateLabel · ${formatBytes(progress.bytesSent.toLong())} / ${formatBytes(progress.totalBytes.toLong())}"
                        else ->
                            progress.statusMessage.ifBlank { stateLabel }
                    }
                    Text(
                        text = subtitle,
                        style = MaterialTheme.typography.bodyMedium.copy(
                            color = if (isError) CoasterErrorRed else CoasterTextSecondary,
                            fontSize = 13.sp
                        ),
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                }

                Spacer(modifier = Modifier.width(6.dp))

                if (isFinished) {
                    TextButton(onClick = onDismiss) {
                        Text(
                            text = "关闭",
                            style = MaterialTheme.typography.labelLarge.copy(
                                color = CoasterBluePrimary,
                                fontWeight = FontWeight.SemiBold
                            )
                        )
                    }
                } else {
                    TextButton(
                        onClick = onCancel,
                        enabled = progress.state != UploadState.CANCELLING
                    ) {
                        Text(
                            text = if (progress.state == UploadState.CANCELLING) "取消中" else "取消",
                            style = MaterialTheme.typography.labelLarge.copy(
                                color = CoasterTextSecondary,
                                fontWeight = FontWeight.Medium
                            )
                        )
                    }
                }
            }

            Spacer(modifier = Modifier.height(12.dp))

            val barProgress = when (progress.state) {
                UploadState.SUCCESS -> 1f
                UploadState.VERIFYING, UploadState.COMMITTING -> 0.96f
                else -> progress.progressFraction
            }
            LinearProgressIndicator(
                progress = { barProgress },
                modifier = Modifier
                    .fillMaxWidth()
                    .height(7.dp)
                    .clip(RoundedCornerShape(999.dp)),
                color = accentColor,
                trackColor = Color(0xFFEAF0FC),
                strokeCap = StrokeCap.Round
            )
        }
    }
}

fun uploadStateLabel(state: UploadState): String = when (state) {
    UploadState.IDLE -> "空闲"
    UploadState.PREPARING -> "准备资源中"
    UploadState.READY -> "已就绪"
    UploadState.REQUESTING -> "请求传输中"
    UploadState.TRANSFERRING -> "正在上传"
    UploadState.VERIFYING -> "校验完整性"
    UploadState.COMMITTING -> "写入生效中"
    UploadState.SUCCESS -> "上传完成"
    UploadState.FAILED -> "上传失败"
    UploadState.CANCELLING -> "正在取消"
    UploadState.CANCELLED -> "已取消"
}

fun formatBytes(bytes: Long): String {
    if (bytes <= 0L) return "0 B"
    return when {
        bytes < 1024L -> "$bytes B"
        bytes < 1024L * 1024L -> String.format(Locale.US, "%.1f KB", bytes / 1024.0)
        else -> String.format(Locale.US, "%.2f MB", bytes / (1024.0 * 1024.0))
    }
}

fun formatDurationMs(ms: Long): String {
    val safeMs = ms.coerceAtLeast(0L)
    val totalSeconds = safeMs / 1000L
    val minutes = totalSeconds / 60L
    val seconds = totalSeconds % 60L
    val tenths = (safeMs % 1000L) / 100L
    return if (minutes > 0L) {
        String.format(Locale.US, "%d:%02d.%d", minutes, seconds, tenths)
    } else {
        String.format(Locale.US, "%d.%ds", seconds, tenths)
    }
}
