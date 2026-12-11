package com.smartwatercoaster.app.feature.resources

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Crop
import androidx.compose.material.icons.rounded.GraphicEq
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material.icons.rounded.MusicNote
import androidx.compose.material.icons.rounded.NotificationsActive
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.SentimentSatisfied
import androidx.compose.material.icons.rounded.Storage
import androidx.compose.material.icons.rounded.Timer
import androidx.compose.material.icons.rounded.Upload
import androidx.compose.material.icons.rounded.Wallpaper
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RangeSlider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.ui.platform.LocalContext
import androidx.compose.runtime.rememberCoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.smartwatercoaster.app.core.model.AudioSlotInfo
import com.smartwatercoaster.app.core.model.AudioSpec
import com.smartwatercoaster.app.core.model.ImageSlotInfo
import com.smartwatercoaster.app.core.model.ImageSlotType
import com.smartwatercoaster.app.core.model.ImageSpec
import com.smartwatercoaster.app.core.model.SlotStatus
import com.smartwatercoaster.app.core.model.UploadState
import com.smartwatercoaster.app.core.ui.components.CoasterCard
import com.smartwatercoaster.app.core.ui.components.CoasterOutlinedButton
import com.smartwatercoaster.app.core.ui.components.CoasterPrimaryButton
import com.smartwatercoaster.app.core.ui.components.DisconnectedGuideCard
import com.smartwatercoaster.app.core.ui.components.FeedbackBanner
import com.smartwatercoaster.app.core.ui.components.StatusPill
import com.smartwatercoaster.app.core.ui.components.StatusPillTone
import com.smartwatercoaster.app.core.ui.components.UploadProgressCard
import com.smartwatercoaster.app.core.ui.components.formatBytes
import com.smartwatercoaster.app.core.ui.components.formatDurationMs
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterBluePrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterCardBorder
import com.smartwatercoaster.app.core.ui.theme.CoasterErrorRed
import com.smartwatercoaster.app.core.ui.theme.CoasterSurfaceWhite
import com.smartwatercoaster.app.core.ui.theme.CoasterTextPrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterTextSecondary
import com.smartwatercoaster.app.media.audio.AudioPlaybackState
import com.smartwatercoaster.app.media.audio.TrimRange
import com.smartwatercoaster.app.media.image.CropRect

@Composable
fun ResourceScreen(
    viewModel: ResourceViewModel,
    onGoToDevice: () -> Unit
) {
    val uiState by viewModel.uiState.collectAsState()

    var pendingImageSlot by remember { mutableStateOf<ImageSlotType?>(null) }
    var pendingAudioSlot by remember { mutableStateOf<AudioSlotInfo?>(null) }

    val imagePickerLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.GetContent()
    ) { uri ->
        val slot = pendingImageSlot
        pendingImageSlot = null
        if (uri != null && slot != null) {
            viewModel.startImageEdit(slot, uri)
        }
    }

    val audioPickerLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.GetContent()
    ) { uri ->
        val slot = pendingAudioSlot
        pendingAudioSlot = null
        if (uri != null && slot != null) {
            viewModel.startAudioEdit(slot, uri)
        }
    }

    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val resourcePicker = rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
        if (uri != null) scope.launch {
            try {
                val bytes = withContext(Dispatchers.IO) {
                    context.contentResolver.openInputStream(uri)?.use { stream ->
                        val buffer = java.io.ByteArrayOutputStream()
                        val chunk = ByteArray(8192)
                        var count: Int
                        while (stream.read(chunk).also { count = it } > 0) {
                            require(buffer.size() + count <= 2 * 1024 * 1024) { "资源文件超过2MiB" }
                            buffer.write(chunk, 0, count)
                        }
                        buffer.toByteArray()
                    } ?: error("无法打开资源文件")
                }
                viewModel.importResource(bytes)
            } catch (e: Exception) {
                if (e is kotlinx.coroutines.CancellationException) throw e
                viewModel.showImportError(e.message ?: "读取资源失败")
            }
        }
    }
    val showUploadCard = uiState.uploadProgress.state != UploadState.IDLE

    Box(modifier = Modifier.fillMaxSize()) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(horizontal = 20.dp, vertical = 16.dp)
        ) {
            // Header
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.Top,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = "资源管理",
                        style = MaterialTheme.typography.headlineLarge
                    )
                    Spacer(modifier = Modifier.height(4.dp))
                    Text(
                        text = "4个图片槽位 · 10个语音槽位",
                        style = MaterialTheme.typography.bodyMedium
                    )
                }

                if (uiState.isConnected) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(4.dp)
                    ) {
                        StatusPill(
                            text = "可用 ${formatBytes(uiState.storageFreeBytes)}",
                            tone = StatusPillTone.Primary,
                            icon = Icons.Rounded.Storage
                        )
                        IconButton(
                            onClick = { viewModel.refreshSlots() },
                            enabled = !uiState.isLoadingSlots,
                            modifier = Modifier.size(36.dp)
                        ) {
                            if (uiState.isLoadingSlots) {
                                CircularProgressIndicator(
                                    modifier = Modifier.size(18.dp),
                                    color = CoasterBluePrimary,
                                    strokeWidth = 2.dp
                                )
                            } else {
                                Icon(
                                    imageVector = Icons.Rounded.Refresh,
                                    contentDescription = "刷新槽位",
                                    tint = CoasterBluePrimary,
                                    modifier = Modifier.size(20.dp)
                                )
                            }
                        }
                    }
                }
            }

            Spacer(modifier = Modifier.height(16.dp))

            if (!uiState.isConnected) {
                DisconnectedGuideCard(
                    onGoToDevice = onGoToDevice,
                    title = "请先连接智能水杯垫",
                    description = "连接杯垫后即可查看 4 个图片槽位与 10 个语音槽位，并裁剪上传自定义资源。"
                )
                return@Column
            }

            // Inline Messages
            if (uiState.errorMessage != null) {
                FeedbackBanner(
                    message = uiState.errorMessage!!,
                    isError = true,
                    onDismiss = { viewModel.clearMessages() }
                )
                Spacer(modifier = Modifier.height(12.dp))
            } else if (uiState.successMessage != null) {
                FeedbackBanner(
                    message = uiState.successMessage!!,
                    isError = false,
                    onDismiss = { viewModel.clearMessages() }
                )
                Spacer(modifier = Modifier.height(12.dp))
            }

            TextButton(onClick = { resourcePicker.launch("*/*") }, enabled = !uiState.uploadProgress.isActive) {
                Text("导入天气图标、字库或已处理资源")
            }
            // Segmented Pill Toggle
            ResourceSegmentedToggle(
                selectedTab = uiState.selectedTab,
                onSelect = { viewModel.selectTab(it) }
            )

            Spacer(modifier = Modifier.height(16.dp))

            val bottomListPadding = if (showUploadCard) 144.dp else 16.dp

            when (uiState.selectedTab) {
                ResourceTab.IMAGE -> {
                    val slots = if (uiState.imageSlots.isNotEmpty()) {
                        uiState.imageSlots
                    } else {
                        ImageSlotType.entries.map { ImageSlotInfo(slotType = it, status = SlotStatus.EMPTY) }
                    }
                    LazyColumn(
                        modifier = Modifier.weight(1f),
                        contentPadding = PaddingValues(bottom = bottomListPadding),
                        verticalArrangement = Arrangement.spacedBy(12.dp)
                    ) {
                        val rows = slots.chunked(2)
                        items(rows) { rowSlots ->
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.spacedBy(12.dp)
                            ) {
                                rowSlots.forEach { slot ->
                                    ImageSlotCard(
                                        slot = slot,
                                        enabled = !uiState.uploadProgress.isActive,
                                        modifier = Modifier.weight(1f),
                                        onClick = {
                                            pendingImageSlot = slot.slotType
                                            imagePickerLauncher.launch("image/*")
                                        }
                                    )
                                }
                                if (rowSlots.size == 1) {
                                    Spacer(modifier = Modifier.weight(1f))
                                }
                            }
                        }
                    }
                }

                ResourceTab.AUDIO -> {
                    val slots = if (uiState.audioSlots.isNotEmpty()) {
                        uiState.audioSlots
                    } else {
                        (0 until 10).map { AudioSlotInfo(slotIndex = it, status = SlotStatus.EMPTY) }
                    }
                    LazyColumn(
                        modifier = Modifier.weight(1f),
                        contentPadding = PaddingValues(bottom = bottomListPadding),
                        verticalArrangement = Arrangement.spacedBy(10.dp)
                    ) {
                        items(slots, key = { it.slotIndex }) { slot ->
                            AudioSlotCard(
                                slot = slot,
                                enabled = !uiState.uploadProgress.isActive,
                                onSelectAudio = {
                                    pendingAudioSlot = slot
                                    audioPickerLauncher.launch("audio/*")
                                }
                            )
                        }
                    }
                }
            }
        }

        // Bottom Floating Upload Progress Card
        if (showUploadCard) {
            Box(
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 14.dp)
            ) {
                UploadProgressCard(
                    progress = uiState.uploadProgress,
                    onCancel = { viewModel.cancelUpload() },
                    onDismiss = { viewModel.dismissUploadResult() }
                )
            }
        }
    }

    // Image Crop & Preview Modal
    uiState.imageEditDraft?.let { draft ->
        ImageEditDialog(
            draft = draft,
            imageSpec = com.smartwatercoaster.app.media.ResourcePackageCodec.imageSpec(draft.slotType.slotIndex),
            onCropChange = { viewModel.updateCropRect(it) },
            onConfirmUpload = { viewModel.processAndUploadImage() },
            onDismiss = { viewModel.dismissImageEdit() }
        )
    }

    // Audio Trim & Preview Modal
    uiState.audioEditDraft?.let { draft ->
        AudioEditDialog(
            draft = draft,
            audioSpec = com.smartwatercoaster.app.media.ResourcePackageCodec.audioSpec(draft.slotInfo.slotIndex),
            playbackState = uiState.audioPlaybackState,
            onTrimChange = { viewModel.updateTrimRange(it) },
            onTogglePlay = { viewModel.toggleAudioPreview() },
            onConfirmUpload = { viewModel.processAndUploadAudio() },
            onDismiss = { viewModel.dismissAudioEdit() }
        )
    }
}

@Composable
private fun ResourceSegmentedToggle(
    selectedTab: ResourceTab,
    onSelect: (ResourceTab) -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(16.dp),
        color = CoasterSurfaceWhite,
        border = BorderStroke(1.dp, CoasterCardBorder)
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(4.dp),
            horizontalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            SegmentedTabItem(
                label = "图片",
                icon = Icons.Rounded.Image,
                selected = selectedTab == ResourceTab.IMAGE,
                modifier = Modifier.weight(1f),
                onClick = { onSelect(ResourceTab.IMAGE) }
            )
            SegmentedTabItem(
                label = "音频",
                icon = Icons.Rounded.GraphicEq,
                selected = selectedTab == ResourceTab.AUDIO,
                modifier = Modifier.weight(1f),
                onClick = { onSelect(ResourceTab.AUDIO) }
            )
        }
    }
}

@Composable
private fun SegmentedTabItem(
    label: String,
    icon: ImageVector,
    selected: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    Surface(
        modifier = modifier
            .clip(RoundedCornerShape(12.dp))
            .clickable(onClick = onClick),
        shape = RoundedCornerShape(12.dp),
        color = if (selected) CoasterBluePrimary else Color.Transparent
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(vertical = 10.dp),
            horizontalArrangement = Arrangement.Center,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = if (selected) Color.White else CoasterTextSecondary,
                modifier = Modifier.size(18.dp)
            )
            Spacer(modifier = Modifier.width(6.dp))
            Text(
                text = label,
                style = MaterialTheme.typography.titleMedium.copy(
                    color = if (selected) Color.White else CoasterTextSecondary,
                    fontSize = 15.sp
                )
            )
        }
    }
}

@Composable
private fun ImageSlotCard(
    slot: ImageSlotInfo,
    enabled: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    val icon = when (slot.slotType) {
        ImageSlotType.MAIN_BACKGROUND -> Icons.Rounded.Wallpaper
        ImageSlotType.IDLE_EXPRESSION -> Icons.Rounded.SentimentSatisfied
        ImageSlotType.COUNTDOWN_EXPRESSION -> Icons.Rounded.Timer
        ImageSlotType.REMINDER_EXPRESSION -> Icons.Rounded.NotificationsActive
    }
    val (statusText, statusTone) = slotStatusBadge(slot.status)

    Surface(
        modifier = modifier
            .clip(RoundedCornerShape(20.dp))
            .clickable(enabled = enabled, onClick = onClick),
        shape = RoundedCornerShape(20.dp),
        color = CoasterSurfaceWhite,
        shadowElevation = 2.dp,
        border = BorderStroke(1.dp, CoasterCardBorder)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(14.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            // Soft-blue preview artwork container
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .height(92.dp)
                    .clip(RoundedCornerShape(14.dp))
                    .background(Color(0xFFEEF4FF)),
                contentAlignment = Alignment.Center
            ) {
                Box(
                    modifier = Modifier
                        .size(48.dp)
                        .clip(CircleShape)
                        .background(CoasterSurfaceWhite),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        imageVector = icon,
                        contentDescription = null,
                        tint = CoasterBluePrimary,
                        modifier = Modifier.size(26.dp)
                    )
                }
            }

            Spacer(modifier = Modifier.height(12.dp))

            Text(
                text = slot.slotType.displayName,
                style = MaterialTheme.typography.titleMedium.copy(fontSize = 15.sp),
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )

            Spacer(modifier = Modifier.height(6.dp))

            StatusPill(text = statusText, tone = statusTone)

            Spacer(modifier = Modifier.height(6.dp))

            val metaText = if (slot.sizeBytes > 0L) {
                formatBytes(slot.sizeBytes)
            } else {
                "点击选择图片"
            }
            Text(
                text = metaText,
                style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary),
                maxLines = 1
            )
        }
    }
}

@Composable
private fun AudioSlotCard(
    slot: AudioSlotInfo,
    enabled: Boolean,
    onSelectAudio: () -> Unit
) {
    val (statusText, statusTone) = slotStatusBadge(slot.status)

    CoasterCard(
        cornerRadius = 18.dp,
        contentPadding = PaddingValues(horizontal = 14.dp, vertical = 12.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(42.dp)
                    .clip(RoundedCornerShape(12.dp))
                    .background(CoasterBlueContainer),
                contentAlignment = Alignment.Center
            ) {
                Text(
                    text = "${slot.slotIndex + 1}",
                    style = MaterialTheme.typography.titleMedium.copy(
                        color = CoasterBluePrimary,
                        fontWeight = FontWeight.Bold
                    )
                )
            }

            Spacer(modifier = Modifier.width(12.dp))

            Column(modifier = Modifier.weight(1f)) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Text(
                        text = slot.displayName,
                        style = MaterialTheme.typography.titleMedium.copy(fontSize = 15.sp),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    StatusPill(text = statusText, tone = statusTone)
                }
                Spacer(modifier = Modifier.height(3.dp))
                val detail = if (slot.sizeBytes > 0L || slot.durationMs > 0L) {
                    "${formatDurationMs(slot.durationMs)} · ${formatBytes(slot.sizeBytes)}"
                } else {
                    "尚未上传语音"
                }
                Text(
                    text = detail,
                    style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                )
            }

            Spacer(modifier = Modifier.width(8.dp))

            Button(
                onClick = onSelectAudio,
                enabled = enabled,
                shape = RoundedCornerShape(12.dp),
                colors = ButtonDefaults.buttonColors(
                    containerColor = CoasterBlueContainer,
                    contentColor = CoasterBluePrimary,
                    disabledContainerColor = Color(0xFFF0F3FA),
                    disabledContentColor = CoasterTextSecondary
                ),
                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp),
                elevation = ButtonDefaults.buttonElevation(defaultElevation = 0.dp)
            ) {
                Icon(
                    imageVector = Icons.Rounded.Upload,
                    contentDescription = null,
                    modifier = Modifier.size(16.dp)
                )
                Spacer(modifier = Modifier.width(4.dp))
                Text(
                    text = "选择音频",
                    style = MaterialTheme.typography.labelMedium.copy(fontWeight = FontWeight.SemiBold)
                )
            }
        }
    }
}

private fun slotStatusBadge(status: SlotStatus): Pair<String, StatusPillTone> = when (status) {
    SlotStatus.OCCUPIED -> "已自定义" to StatusPillTone.Success
    SlotStatus.DEFAULT_BUILTIN -> "内置默认" to StatusPillTone.Primary
    SlotStatus.EMPTY -> "空槽位" to StatusPillTone.Neutral
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun ImageEditDialog(
    draft: ImageEditDraft,
    imageSpec: ImageSpec,
    onCropChange: (CropRect) -> Unit,
    onConfirmUpload: () -> Unit,
    onDismiss: () -> Unit
) {
    Dialog(
        onDismissRequest = { if (!draft.isProcessing) onDismiss() },
        properties = DialogProperties(usePlatformDefaultWidth = false)
    ) {
        Surface(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp),
            shape = RoundedCornerShape(24.dp),
            color = CoasterSurfaceWhite,
            border = BorderStroke(1.dp, CoasterCardBorder)
        ) {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .verticalScroll(rememberScrollState())
                    .padding(20.dp),
                verticalArrangement = Arrangement.spacedBy(14.dp)
            ) {
                // Title row
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Column {
                        Text(
                            text = "裁剪图片 · ${draft.slotType.displayName}",
                            style = MaterialTheme.typography.titleLarge
                        )
                        Spacer(modifier = Modifier.height(2.dp))
                        Text(
                            text = "目标规格：${imageSpec.widthPx}×${imageSpec.heightPx} ${imageSpec.format.name} · 上限 ${formatBytes(imageSpec.maxBytes.toLong())}",
                            style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                        )
                    }
                    IconButton(
                        onClick = onDismiss,
                        enabled = !draft.isProcessing
                    ) {
                        Icon(
                            imageVector = Icons.Rounded.Close,
                            contentDescription = "关闭",
                            tint = CoasterTextSecondary
                        )
                    }
                }

                // Image preview + live crop box overlay
                val bitmap = draft.previewBitmap
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .aspectRatio(
                            if (bitmap != null && bitmap.height > 0) {
                                (bitmap.width.toFloat() / bitmap.height.toFloat()).coerceIn(0.65f, 1.8f)
                            } else {
                                1f
                            }
                        )
                        .clip(RoundedCornerShape(16.dp))
                        .background(Color(0xFFEEF4FF)),
                    contentAlignment = Alignment.Center
                ) {
                    if (bitmap != null) {
                        Image(
                            bitmap = bitmap.asImageBitmap(),
                            contentDescription = "图片预览",
                            contentScale = ContentScale.FillBounds,
                            modifier = Modifier.fillMaxSize()
                        )
                        Canvas(modifier = Modifier.fillMaxSize()) {
                            val rectLeft = draft.cropRect.left * size.width
                            val rectTop = draft.cropRect.top * size.height
                            val rectRight = draft.cropRect.right * size.width
                            val rectBottom = draft.cropRect.bottom * size.height
                            val maskColor = Color.Black.copy(alpha = 0.45f)

                            // Top mask
                            drawRect(maskColor, Offset.Zero, Size(size.width, rectTop))
                            // Bottom mask
                            drawRect(maskColor, Offset(0f, rectBottom), Size(size.width, size.height - rectBottom))
                            // Left mask
                            drawRect(maskColor, Offset(0f, rectTop), Size(rectLeft, rectBottom - rectTop))
                            // Right mask
                            drawRect(maskColor, Offset(rectRight, rectTop), Size(size.width - rectRight, rectBottom - rectTop))

                            // Crop border
                            drawRect(
                                color = Color.White,
                                topLeft = Offset(rectLeft, rectTop),
                                size = Size(rectRight - rectLeft, rectBottom - rectTop),
                                style = Stroke(width = 2.5.dp.toPx())
                            )
                        }
                    } else if (draft.isProcessing) {
                        CircularProgressIndicator(color = CoasterBluePrimary)
                    } else {
                        Text(
                            text = "无法加载预览图",
                            style = MaterialTheme.typography.bodyMedium
                        )
                    }
                }

                // Quick crop presets
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    CoasterOutlinedButton(
                        text = "居中方形",
                        onClick = {
                            if (bitmap != null && bitmap.width > 0 && bitmap.height > 0) {
                                val w = bitmap.width.toFloat()
                                val h = bitmap.height.toFloat()
                                if (w >= h) {
                                    val halfSpan = (h / w) / 2f
                                    onCropChange(CropRect(0.5f - halfSpan, 0f, 0.5f + halfSpan, 1f))
                                } else {
                                    val halfSpan = (w / h) / 2f
                                    onCropChange(CropRect(0f, 0.5f - halfSpan, 1f, 0.5f + halfSpan))
                                }
                            } else {
                                onCropChange(CropRect(0.1f, 0.1f, 0.9f, 0.9f))
                            }
                        },
                        enabled = !draft.isProcessing,
                        leadingIcon = Icons.Rounded.Crop,
                        modifier = Modifier.weight(1f)
                    )
                    CoasterOutlinedButton(
                        text = "完整画面",
                        onClick = { onCropChange(CropRect(0f, 0f, 1f, 1f)) },
                        enabled = !draft.isProcessing,
                        modifier = Modifier.weight(1f)
                    )
                }

                // Horizontal & vertical range sliders
                Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(
                        text = "水平裁剪范围：${(draft.cropRect.left * 100).toInt()}% - ${(draft.cropRect.right * 100).toInt()}%",
                        style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                    )
                    RangeSlider(
                        value = draft.cropRect.left..draft.cropRect.right,
                        onValueChange = { range ->
                            onCropChange(draft.cropRect.copy(left = range.start, right = range.endInclusive))
                        },
                        valueRange = 0f..1f,
                        enabled = !draft.isProcessing,
                        colors = SliderDefaults.colors(
                            thumbColor = CoasterBluePrimary,
                            activeTrackColor = CoasterBluePrimary,
                            inactiveTrackColor = CoasterBlueContainer
                        )
                    )

                    Text(
                        text = "垂直裁剪范围：${(draft.cropRect.top * 100).toInt()}% - ${(draft.cropRect.bottom * 100).toInt()}%",
                        style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                    )
                    RangeSlider(
                        value = draft.cropRect.top..draft.cropRect.bottom,
                        onValueChange = { range ->
                            onCropChange(draft.cropRect.copy(top = range.start, bottom = range.endInclusive))
                        },
                        valueRange = 0f..1f,
                        enabled = !draft.isProcessing,
                        colors = SliderDefaults.colors(
                            thumbColor = CoasterBluePrimary,
                            activeTrackColor = CoasterBluePrimary,
                            inactiveTrackColor = CoasterBlueContainer
                        )
                    )
                }

                if (draft.errorMessage != null) {
                    Text(
                        text = draft.errorMessage,
                        style = MaterialTheme.typography.bodyMedium.copy(
                            color = CoasterErrorRed,
                            fontWeight = FontWeight.Medium
                        )
                    )
                }

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    TextButton(
                        onClick = onDismiss,
                        enabled = !draft.isProcessing,
                        modifier = Modifier.height(52.dp)
                    ) {
                        Text(
                            text = "取消",
                            style = MaterialTheme.typography.titleMedium.copy(color = CoasterTextSecondary)
                        )
                    }
                    CoasterPrimaryButton(
                        text = if (draft.isProcessing) "编码处理中..." else "编码并上传",
                        onClick = onConfirmUpload,
                        enabled = !draft.isProcessing && draft.previewBitmap != null,
                        isLoading = draft.isProcessing,
                        modifier = Modifier.weight(1f)
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun AudioEditDialog(
    draft: AudioEditDraft,
    audioSpec: AudioSpec,
    playbackState: AudioPlaybackState,
    onTrimChange: (TrimRange) -> Unit,
    onTogglePlay: () -> Unit,
    onConfirmUpload: () -> Unit,
    onDismiss: () -> Unit
) {
    val totalDurationMs = (draft.metadata?.durationMs ?: draft.trimRange.endMs).coerceAtLeast(100L)
    val trimmedMs = draft.trimRange.durationMs
    val exceedsMaxDuration = trimmedMs > audioSpec.maxDurationMs

    Dialog(
        onDismissRequest = { if (!draft.isProcessing) onDismiss() },
        properties = DialogProperties(usePlatformDefaultWidth = false)
    ) {
        Surface(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp),
            shape = RoundedCornerShape(24.dp),
            color = CoasterSurfaceWhite,
            border = BorderStroke(1.dp, CoasterCardBorder)
        ) {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .verticalScroll(rememberScrollState())
                    .padding(20.dp),
                verticalArrangement = Arrangement.spacedBy(14.dp)
            ) {
                // Header
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = "截取音频 · ${draft.slotInfo.displayName}",
                            style = MaterialTheme.typography.titleLarge
                        )
                        Spacer(modifier = Modifier.height(2.dp))
                        Text(
                            text = "目标规格：${audioSpec.sampleRateHz} Hz ${audioSpec.bitsPerSample}bit WAV · 最长 ${audioSpec.maxDurationMs / 1000}s",
                            style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                        )
                    }
                    IconButton(
                        onClick = onDismiss,
                        enabled = !draft.isProcessing
                    ) {
                        Icon(
                            imageVector = Icons.Rounded.Close,
                            contentDescription = "关闭",
                            tint = CoasterTextSecondary
                        )
                    }
                }

                // File summary & preview player
                Surface(
                    modifier = Modifier.fillMaxWidth(),
                    shape = RoundedCornerShape(16.dp),
                    color = Color(0xFFF6F9FF),
                    border = BorderStroke(1.dp, CoasterCardBorder)
                ) {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(14.dp),
                        verticalArrangement = Arrangement.spacedBy(10.dp)
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Box(
                                modifier = Modifier
                                    .size(40.dp)
                                    .clip(CircleShape)
                                    .background(CoasterBlueContainer),
                                contentAlignment = Alignment.Center
                            ) {
                                Icon(
                                    imageVector = Icons.Rounded.MusicNote,
                                    contentDescription = null,
                                    tint = CoasterBluePrimary,
                                    modifier = Modifier.size(20.dp)
                                )
                            }
                            Spacer(modifier = Modifier.width(10.dp))
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    text = draft.metadata?.displayName ?: "音频文件",
                                    style = MaterialTheme.typography.titleMedium.copy(fontSize = 15.sp),
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                                Text(
                                    text = "原时长 ${formatDurationMs(totalDurationMs)}",
                                    style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                                )
                            }
                            Spacer(modifier = Modifier.width(8.dp))
                            Surface(
                                modifier = Modifier
                                    .size(42.dp)
                                    .clip(CircleShape)
                                    .clickable(enabled = !draft.isProcessing && playbackState.isLoaded) {
                                        onTogglePlay()
                                    },
                                shape = CircleShape,
                                color = if (playbackState.isLoaded) CoasterBluePrimary else Color(0xFFCAD6EE)
                            ) {
                                Box(contentAlignment = Alignment.Center) {
                                    Icon(
                                        imageVector = if (playbackState.isPlaying) Icons.Rounded.Pause else Icons.Rounded.PlayArrow,
                                        contentDescription = if (playbackState.isPlaying) "暂停试听" else "试听片段",
                                        tint = Color.White,
                                        modifier = Modifier.size(22.dp)
                                    )
                                }
                            }
                        }

                        // Playback progress bar
                        val playDuration = playbackState.durationMs.coerceAtLeast(totalDurationMs).coerceAtLeast(1L)
                        val playFraction = (playbackState.positionMs.toFloat() / playDuration.toFloat()).coerceIn(0f, 1f)
                        LinearProgressIndicator(
                            progress = { playFraction },
                            modifier = Modifier
                                .fillMaxWidth()
                                .height(6.dp)
                                .clip(RoundedCornerShape(999.dp)),
                            color = CoasterBluePrimary,
                            trackColor = Color(0xFFE3ECFC),
                            strokeCap = StrokeCap.Round
                        )
                    }
                }

                // Trim RangeSlider
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween
                    ) {
                        Text(
                            text = "开始：${formatDurationMs(draft.trimRange.startMs)}",
                            style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                        )
                        Text(
                            text = "截取：${formatDurationMs(trimmedMs)}",
                            style = MaterialTheme.typography.labelMedium.copy(
                                color = if (exceedsMaxDuration) CoasterErrorRed else CoasterBluePrimary,
                                fontWeight = FontWeight.SemiBold
                            )
                        )
                        Text(
                            text = "结束：${formatDurationMs(draft.trimRange.endMs)}",
                            style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
                        )
                    }

                    val sliderStart = draft.trimRange.startMs.toFloat().coerceIn(0f, totalDurationMs.toFloat())
                    val sliderEnd = draft.trimRange.endMs.toFloat().coerceIn(sliderStart, totalDurationMs.toFloat())

                    RangeSlider(
                        value = sliderStart..sliderEnd,
                        onValueChange = { range ->
                            onTrimChange(
                                TrimRange(
                                    startMs = range.start.toLong(),
                                    endMs = range.endInclusive.toLong()
                                )
                            )
                        },
                        valueRange = 0f..totalDurationMs.toFloat(),
                        enabled = !draft.isProcessing && draft.metadata != null,
                        colors = SliderDefaults.colors(
                            thumbColor = CoasterBluePrimary,
                            activeTrackColor = if (exceedsMaxDuration) CoasterErrorRed else CoasterBluePrimary,
                            inactiveTrackColor = CoasterBlueContainer
                        )
                    )

                    if (exceedsMaxDuration) {
                        Text(
                            text = "截取时长超过上限（最长 ${audioSpec.maxDurationMs / 1000} 秒），请缩短区间",
                            style = MaterialTheme.typography.labelMedium.copy(color = CoasterErrorRed)
                        )
                    }
                }

                val combinedError = draft.errorMessage ?: playbackState.errorMessage
                if (combinedError != null) {
                    Text(
                        text = combinedError,
                        style = MaterialTheme.typography.bodyMedium.copy(
                            color = CoasterErrorRed,
                            fontWeight = FontWeight.Medium
                        )
                    )
                }

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    TextButton(
                        onClick = onDismiss,
                        enabled = !draft.isProcessing,
                        modifier = Modifier.height(52.dp)
                    ) {
                        Text(
                            text = "取消",
                            style = MaterialTheme.typography.titleMedium.copy(color = CoasterTextSecondary)
                        )
                    }
                    CoasterPrimaryButton(
                        text = if (draft.isProcessing) "转码处理中..." else "转码并上传",
                        onClick = onConfirmUpload,
                        enabled = !draft.isProcessing && draft.metadata != null && trimmedMs > 0L && !exceedsMaxDuration,
                        isLoading = draft.isProcessing,
                        modifier = Modifier.weight(1f)
                    )
                }
            }
        }
    }
}
