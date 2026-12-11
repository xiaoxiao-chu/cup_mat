package com.smartwatercoaster.app.feature.settings

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Remove
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.smartwatercoaster.app.core.ui.components.CoasterCard
import com.smartwatercoaster.app.core.ui.components.CoasterPrimaryButton
import com.smartwatercoaster.app.core.ui.components.DisconnectedGuideCard
import com.smartwatercoaster.app.core.ui.components.FeedbackBanner
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueLight
import com.smartwatercoaster.app.core.ui.theme.CoasterBluePrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterCardBorder
import com.smartwatercoaster.app.core.ui.theme.CoasterSurfaceWhite
import com.smartwatercoaster.app.core.ui.theme.CoasterTextPrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterTextSecondary
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

@Composable
fun SettingsScreen(
    viewModel: SettingsViewModel,
    onGoToDevice: () -> Unit
) {
    val uiState by viewModel.uiState.collectAsState()
    val scrollState = rememberScrollState()

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(scrollState)
            .padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        // Header
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "提醒时长",
                    style = MaterialTheme.typography.headlineLarge
                )
                Spacer(modifier = Modifier.height(4.dp))
                val subtitle = when {
                    !uiState.isConnected -> "连接杯垫后即可调整喝水提醒间隔"
                    uiState.isLoading -> "正在从杯垫读取当前设置..."
                    uiState.savedMinutes != null -> "下一轮提醒间隔：${uiState.savedMinutes} 分钟"
                    else -> "滑动圆环或选择快捷时长"
                }
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodyMedium
                )
            }

            if (uiState.isConnected) {
                IconButton(
                    onClick = { viewModel.loadCurrentReminder() },
                    enabled = !uiState.isLoading && !uiState.isSaving
                ) {
                    if (uiState.isLoading) {
                        CircularProgressIndicator(
                            modifier = Modifier.size(20.dp),
                            color = CoasterBluePrimary,
                            strokeWidth = 2.dp
                        )
                    } else {
                        Icon(
                            imageVector = Icons.Rounded.Refresh,
                            contentDescription = "重新读取设置",
                            tint = CoasterBluePrimary
                        )
                    }
                }
            }
        }

        if (!uiState.isConnected) {
            DisconnectedGuideCard(
                onGoToDevice = onGoToDevice,
                title = "请先连接智能水杯垫",
                description = "连接杯垫后，系统会自动读取当前提醒时长，并支持通过蓝牙写入新配置。"
            )
            return@Column
        }

        // Feedback Banner (strictly shown after device ACK or error)
        if (uiState.errorMessage != null) {
            FeedbackBanner(
                message = uiState.errorMessage!!,
                isError = true,
                onDismiss = { viewModel.clearFeedback() }
            )
        } else if (uiState.isSuccessFeedback && uiState.feedbackMessage != null) {
            FeedbackBanner(
                message = uiState.feedbackMessage!!,
                isError = false,
                onDismiss = { viewModel.clearFeedback() }
            )
        }

        // Main Card
        CoasterCard(
            contentPadding = PaddingValues(horizontal = 20.dp, vertical = 26.dp)
        ) {
            Column(
                modifier = Modifier.fillMaxWidth(),
                horizontalAlignment = Alignment.CenterHorizontally
            ) {
                CircularDurationDial(
                    minutes = uiState.draftMinutes,
                    minMinutes = uiState.minMinutes,
                    maxMinutes = uiState.maxMinutes,
                    stepMinutes = uiState.stepMinutes,
                    enabled = !uiState.isSaving && !uiState.isLoading,
                    onMinutesChange = { viewModel.updateDraftMinutes(it) }
                )

                Spacer(modifier = Modifier.height(14.dp))

                // Fine-step accessibility controls
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(20.dp)
                ) {
                    StepCircleButton(
                        icon = Icons.Rounded.Remove,
                        contentDescription = "减少 ${uiState.stepMinutes} 分钟",
                        enabled = !uiState.isSaving && !uiState.isLoading && uiState.draftMinutes > uiState.minMinutes,
                        onClick = {
                            viewModel.updateDraftMinutes(uiState.draftMinutes - uiState.stepMinutes)
                        }
                    )
                    Text(
                        text = "${uiState.minMinutes} - ${uiState.maxMinutes} 分钟（步进 ${uiState.stepMinutes} 分钟）",
                        style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                    )
                    StepCircleButton(
                        icon = Icons.Rounded.Add,
                        contentDescription = "增加 ${uiState.stepMinutes} 分钟",
                        enabled = !uiState.isSaving && !uiState.isLoading && uiState.draftMinutes < uiState.maxMinutes,
                        onClick = {
                            viewModel.updateDraftMinutes(uiState.draftMinutes + uiState.stepMinutes)
                        }
                    )
                }

                Spacer(modifier = Modifier.height(22.dp))

                // Quick Preset Chips (15 / 30 / 45 / 60)
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    uiState.quickPresets.forEach { preset ->
                        val isSelected = uiState.draftMinutes == preset
                        Surface(
                            modifier = Modifier
                                .weight(1f)
                                .clip(RoundedCornerShape(14.dp))
                                .clickable(enabled = !uiState.isSaving && !uiState.isLoading) {
                                    viewModel.updateDraftMinutes(preset)
                                },
                            shape = RoundedCornerShape(14.dp),
                            color = if (isSelected) CoasterBluePrimary else Color(0xFFF3F6FD),
                            border = if (isSelected) null else BorderStroke(1.dp, CoasterCardBorder)
                        ) {
                            Text(
                                text = "${preset}分钟",
                                modifier = Modifier.padding(vertical = 11.dp),
                                textAlign = TextAlign.Center,
                                style = MaterialTheme.typography.labelLarge.copy(
                                    color = if (isSelected) Color.White else CoasterTextPrimary,
                                    fontWeight = if (isSelected) FontWeight.SemiBold else FontWeight.Medium
                                )
                            )
                        }
                    }
                }

                Spacer(modifier = Modifier.height(26.dp))

                Text("音量 ${uiState.volume}%", style = MaterialTheme.typography.titleMedium)
                Slider(value = uiState.volume.toFloat(), onValueChange = { viewModel.updateVolume(it.roundToInt()) },
                    valueRange = 0f..100f, enabled = !uiState.isSaving && !uiState.isLoading)
                Text("屏幕与灯光亮度 ${uiState.brightness}%", style = MaterialTheme.typography.titleMedium)
                Slider(value = uiState.brightness.toFloat(), onValueChange = { viewModel.updateBrightness(it.roundToInt()) },
                    valueRange = 0f..100f, enabled = !uiState.isSaving && !uiState.isLoading)
                val lightModes = listOf("关闭", "常亮", "彩虹", "呼吸", "星光")
                Text("灯效：${lightModes[uiState.lightMode.coerceIn(0, 4)]}", style = MaterialTheme.typography.titleMedium)
                Slider(value = uiState.lightMode.toFloat(), onValueChange = { viewModel.updateLightMode(it.roundToInt()) },
                    valueRange = 0f..4f, steps = 3, enabled = !uiState.isSaving && !uiState.isLoading)
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween) {
                    Text("夜间自动调暗（23:00—07:00）", style = MaterialTheme.typography.bodyMedium)
                    Switch(checked = uiState.nightEnabled, onCheckedChange = viewModel::updateNightEnabled,
                        enabled = !uiState.isSaving && !uiState.isLoading)
                }
                OutlinedTextField(value = uiState.city, onValueChange = viewModel::updateCity,
                    label = { Text("天气城市") }, singleLine = true, modifier = Modifier.fillMaxWidth(),
                    enabled = !uiState.isSaving && !uiState.isLoading)
                Spacer(modifier = Modifier.height(16.dp))
                // Save Button
                CoasterPrimaryButton(
                    text = if (uiState.isSaving) "正在同步至杯垫..." else "保存设置",
                    onClick = { viewModel.saveReminder() },
                    enabled = !uiState.isLoading && !uiState.isSaving,
                    isLoading = uiState.isSaving
                )

                Spacer(modifier = Modifier.height(12.dp))

                Text(
                    text = "通过蓝牙同步至杯垫。",
                    style = MaterialTheme.typography.bodyMedium,
                    textAlign = TextAlign.Center
                )
            }
        }

        Spacer(modifier = Modifier.height(12.dp))
    }
}

@Composable
private fun StepCircleButton(
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    contentDescription: String,
    enabled: Boolean,
    onClick: () -> Unit
) {
    Surface(
        modifier = Modifier
            .size(36.dp)
            .clip(CircleShape)
            .clickable(enabled = enabled, onClick = onClick),
        shape = CircleShape,
        color = if (enabled) CoasterBlueContainer else Color(0xFFF2F5FB),
        border = BorderStroke(1.dp, if (enabled) CoasterBluePrimary.copy(alpha = 0.25f) else CoasterCardBorder)
    ) {
        Box(contentAlignment = Alignment.Center) {
            Icon(
                imageVector = icon,
                contentDescription = contentDescription,
                tint = if (enabled) CoasterBluePrimary else CoasterTextSecondary.copy(alpha = 0.5f),
                modifier = Modifier.size(18.dp)
            )
        }
    }
}

@Composable
private fun CircularDurationDial(
    minutes: Int,
    minMinutes: Int,
    maxMinutes: Int,
    stepMinutes: Int,
    enabled: Boolean,
    onMinutesChange: (Int) -> Unit
) {
    val span = (maxMinutes - minMinutes).coerceAtLeast(1)
    val fraction = ((minutes - minMinutes).toFloat() / span.toFloat()).coerceIn(0f, 1f)
    val sweepAngle = (fraction * 360f).coerceIn(8f, 360f)

    fun updateFromOffset(offset: Offset, size: Size) {
        val cx = size.width / 2f
        val cy = size.height / 2f
        val dx = offset.x - cx
        val dy = offset.y - cy
        // 0 degrees at 12 o'clock, clockwise to 360
        val rawDeg = (atan2(dy.toDouble(), dx.toDouble()) * 180.0 / PI + 90.0 + 360.0) % 360.0
        val targetFraction = (rawDeg / 360.0).toFloat().coerceIn(0f, 1f)
        val rawMinutes = minMinutes + targetFraction * span
        val safeStep = stepMinutes.coerceAtLeast(1)
        val snapped = (minMinutes + ((rawMinutes - minMinutes) / safeStep).roundToInt() * safeStep)
            .coerceIn(minMinutes, maxMinutes)
        onMinutesChange(snapped)
    }

    Box(
        modifier = Modifier
            .size(232.dp)
            .pointerInput(minMinutes, maxMinutes, stepMinutes, enabled) {
                if (!enabled) return@pointerInput
                detectTapGestures { offset ->
                    updateFromOffset(offset, Size(size.width.toFloat(), size.height.toFloat()))
                }
            }
            .pointerInput(minMinutes, maxMinutes, stepMinutes, enabled) {
                if (!enabled) return@pointerInput
                detectDragGestures { change, _ ->
                    change.consume()
                    updateFromOffset(change.position, Size(size.width.toFloat(), size.height.toFloat()))
                }
            },
        contentAlignment = Alignment.Center
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val strokeWidth = 18.dp.toPx()
            val inset = strokeWidth / 2f + 12.dp.toPx()
            val arcSize = Size(size.width - inset * 2f, size.height - inset * 2f)
            val topLeft = Offset(inset, inset)
            val center = Offset(size.width / 2f, size.height / 2f)
            val radius = arcSize.width / 2f

            // Inner soft white circle backdrop
            drawCircle(
                color = Color(0xFFF8FBFF),
                radius = radius - strokeWidth / 2f - 4.dp.toPx(),
                center = center
            )

            // Track ring
            drawArc(
                color = Color(0xFFE7EFFD),
                startAngle = 0f,
                sweepAngle = 360f,
                useCenter = false,
                topLeft = topLeft,
                size = arcSize,
                style = Stroke(width = strokeWidth, cap = StrokeCap.Round)
            )

            // Active progress arc
            drawArc(
                brush = Brush.sweepGradient(
                    colors = listOf(CoasterBluePrimary, CoasterBlueLight, CoasterBluePrimary),
                    center = center
                ),
                startAngle = -90f,
                sweepAngle = sweepAngle,
                useCenter = false,
                topLeft = topLeft,
                size = arcSize,
                style = Stroke(width = strokeWidth, cap = StrokeCap.Round)
            )

            // Draggable thumb knob at arc end
            val thumbAngleRad = ((-90f + sweepAngle) * PI / 180.0)
            val thumbCenter = Offset(
                x = center.x + (radius * cos(thumbAngleRad)).toFloat(),
                y = center.y + (radius * sin(thumbAngleRad)).toFloat()
            )
            // Outer blue halo
            drawCircle(
                color = CoasterBluePrimary.copy(alpha = 0.22f),
                radius = 15.dp.toPx(),
                center = thumbCenter
            )
            // White knob with blue ring
            drawCircle(
                color = CoasterSurfaceWhite,
                radius = 10.dp.toPx(),
                center = thumbCenter
            )
            drawCircle(
                color = CoasterBluePrimary,
                radius = 10.dp.toPx(),
                center = thumbCenter,
                style = Stroke(width = 3.dp.toPx())
            )
        }

        // Center big number + label
        Column(horizontalAlignment = Alignment.CenterHorizontally) {
            Text(
                text = minutes.toString(),
                style = MaterialTheme.typography.headlineLarge.copy(
                    fontSize = 54.sp,
                    lineHeight = 58.sp,
                    fontWeight = FontWeight.Bold,
                    color = CoasterTextPrimary
                )
            )
            Spacer(modifier = Modifier.height(2.dp))
            Text(
                text = "分钟",
                style = MaterialTheme.typography.titleMedium.copy(
                    color = CoasterTextSecondary,
                    fontWeight = FontWeight.Medium
                )
            )
        }
    }
}
