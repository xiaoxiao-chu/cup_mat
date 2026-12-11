package com.smartwatercoaster.app.feature.device

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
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
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.BluetoothSearching
import androidx.compose.material.icons.rounded.Bluetooth
import androidx.compose.material.icons.rounded.BluetoothConnected
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.LinkOff
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.Sensors
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material.icons.rounded.WifiOff
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.smartwatercoaster.app.core.model.BleDevice
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.DeviceInfo
import com.smartwatercoaster.app.core.ui.components.CoasterCard
import com.smartwatercoaster.app.core.ui.components.CoasterOutlinedButton
import com.smartwatercoaster.app.core.ui.components.CoasterPrimaryButton
import com.smartwatercoaster.app.core.ui.components.FeedbackBanner
import com.smartwatercoaster.app.core.ui.components.StatusPill
import com.smartwatercoaster.app.core.ui.components.StatusPillTone
import com.smartwatercoaster.app.core.ui.components.formatBytes
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueLight
import com.smartwatercoaster.app.core.ui.theme.CoasterBluePrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterCardBorder
import com.smartwatercoaster.app.core.ui.theme.CoasterErrorRed
import com.smartwatercoaster.app.core.ui.theme.CoasterSuccessGreen
import com.smartwatercoaster.app.core.ui.theme.CoasterSurfaceWhite
import com.smartwatercoaster.app.core.ui.theme.CoasterTextPrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterTextSecondary
import com.smartwatercoaster.app.core.ui.theme.CoasterWarningAmber
import com.smartwatercoaster.app.core.ui.theme.CoasterWarningContainer
import com.smartwatercoaster.app.data.ble.BlePermissionHelper

@Composable
fun DeviceScreen(
    viewModel: DeviceViewModel
) {
    val uiState by viewModel.uiState.collectAsState()
    val connectedId = (uiState.connectionState as? ConnectionState.Connected)?.device?.id
    androidx.compose.runtime.LaunchedEffect(connectedId) {
        if (connectedId != null) while (true) { kotlinx.coroutines.delay(5000); viewModel.refreshDeviceInfo() }
    }
    val context = LocalContext.current
    var localBleError by remember { mutableStateOf<String?>(null) }

    val permissionLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestMultiplePermissions()
    ) { results ->
        val allGranted = results.values.all { it }
        if (allGranted) {
            val readyError = BlePermissionHelper.checkBluetoothReady(context)
            if (readyError != null) {
                localBleError = readyError.message
            } else {
                localBleError = null
                viewModel.startScan()
            }
        } else {
            localBleError = "未授予蓝牙扫描/连接权限，无法搜索附近的智能水杯垫"
        }
    }

    val handleStartScan: () -> Unit = {
        localBleError = null
        if (uiState.isSimulatedMode) {
            viewModel.startScan()
        } else {
            val missing = BlePermissionHelper.getMissingPermissions(context)
            if (missing.isNotEmpty()) {
                permissionLauncher.launch(missing.toTypedArray())
            } else {
                val readyError = BlePermissionHelper.checkBluetoothReady(context)
                if (readyError != null) {
                    localBleError = readyError.message
                } else {
                    viewModel.startScan()
                }
            }
        }
    }

    val scrollState = rememberScrollState()
    val connectionState = uiState.connectionState
    val isConnected = connectionState is ConnectionState.Connected
    val isConnecting = connectionState is ConnectionState.Connecting
    val deviceInfo = uiState.deviceInfo

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(scrollState)
            .padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        // Header Row
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.Top,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "设备连接",
                    style = MaterialTheme.typography.headlineLarge
                )
                Spacer(modifier = Modifier.height(4.dp))
                Text(
                    text = "让每一次喝水，都刚刚好。",
                    style = MaterialTheme.typography.bodyMedium
                )
            }
            Spacer(modifier = Modifier.width(12.dp))
            ModeTogglePill(
                isSimulated = uiState.isSimulatedMode,
                onToggle = { enabled ->
                    localBleError = null
                    viewModel.setSimulatedMode(enabled)
                }
            )
        }

        // Inline Error Banner (BLE readiness or ViewModel error)
        val combinedError = localBleError ?: uiState.errorMessage
        if (combinedError != null) {
            FeedbackBanner(
                message = combinedError,
                isError = true,
                onDismiss = {
                    localBleError = null
                    viewModel.clearError()
                }
            )
        }

        // Hero Device Card
        CoasterCard(
            contentPadding = PaddingValues(horizontal = 20.dp, vertical = 22.dp)
        ) {
            Column(
                modifier = Modifier.fillMaxWidth(),
                horizontalAlignment = Alignment.CenterHorizontally
            ) {
                CoasterIllustration(
                    isConnected = isConnected,
                    isConnecting = isConnecting
                )

                Spacer(modifier = Modifier.height(14.dp))

                Text(
                    text = deviceInfo?.deviceName?.takeIf { it.isNotBlank() }
                        ?: uiState.lastConnectedDevice?.name
                        ?: "智能喝水杯垫",
                    style = MaterialTheme.typography.titleLarge.copy(
                        fontSize = 20.sp,
                        fontWeight = FontWeight.Bold
                    )
                )

                Spacer(modifier = Modifier.height(8.dp))

                ConnectionStatusBadge(connectionState = connectionState)

                Spacer(modifier = Modifier.height(20.dp))

                // Bluetooth & Wi-Fi Status Rows
                Surface(
                    modifier = Modifier.fillMaxWidth(),
                    shape = RoundedCornerShape(16.dp),
                    color = Color(0xFFF6F9FF),
                    border = BorderStroke(1.dp, CoasterCardBorder)
                ) {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 16.dp, vertical = 4.dp)
                    ) {
                        val bleText = when (connectionState) {
                            is ConnectionState.Connected -> "正常"
                            is ConnectionState.Connecting -> "连接中..."
                            is ConnectionState.ConnectionFailed -> "连接失败"
                            is ConnectionState.ConnectionLost -> "连接已断开"
                            is ConnectionState.Disconnected -> "未连接"
                        }
                        val bleColor = when (connectionState) {
                            is ConnectionState.Connected -> CoasterSuccessGreen
                            is ConnectionState.Connecting -> CoasterBluePrimary
                            is ConnectionState.ConnectionFailed,
                            is ConnectionState.ConnectionLost -> CoasterErrorRed
                            is ConnectionState.Disconnected -> CoasterTextSecondary
                        }
                        DeviceStatusRow(
                            icon = if (isConnected) Icons.Rounded.BluetoothConnected else Icons.Rounded.Bluetooth,
                            iconTint = if (isConnected) CoasterBluePrimary else CoasterTextSecondary,
                            label = "蓝牙连接",
                            value = bleText,
                            valueColor = bleColor
                        )

                        HorizontalDivider(color = CoasterCardBorder, thickness = 1.dp)

                        val wifiConnected = isConnected && deviceInfo?.wifiConnected == true
                        val wifiText = when {
                            !isConnected -> "未连接"
                            wifiConnected -> {
                                val ssid = deviceInfo?.wifiSsid?.takeIf { it.isNotBlank() }
                                if (ssid != null) "已连接 · $ssid" else "已连接"
                            }
                            else -> "未配置"
                        }
                        DeviceStatusRow(
                            icon = if (wifiConnected) Icons.Rounded.Wifi else Icons.Rounded.WifiOff,
                            iconTint = if (wifiConnected) CoasterBluePrimary else CoasterTextSecondary,
                            label = "Wi-Fi",
                            value = wifiText,
                            valueColor = if (wifiConnected) CoasterTextPrimary else CoasterTextSecondary
                        )
                    }
                }

                Spacer(modifier = Modifier.height(20.dp))

                // Primary Action Button
                when (connectionState) {
                    is ConnectionState.Connected -> {
                        CoasterPrimaryButton(
                            text = "断开连接",
                            onClick = { viewModel.disconnect() },
                            leadingIcon = Icons.Rounded.LinkOff
                        )
                        if (uiState.isSimulatedMode) {
                            Spacer(modifier = Modifier.height(4.dp))
                            TextButton(
                                onClick = { viewModel.simulateDisconnect() }
                            ) {
                                Text(
                                    text = "模拟异常断线",
                                    style = MaterialTheme.typography.labelMedium.copy(
                                        color = CoasterWarningAmber,
                                        fontWeight = FontWeight.Medium
                                    )
                                )
                            }
                        }
                    }

                    is ConnectionState.Connecting -> {
                        CoasterPrimaryButton(
                            text = "正在连接 ${connectionState.device.name}...",
                            onClick = {},
                            enabled = false,
                            isLoading = true
                        )
                    }

                    is ConnectionState.ConnectionFailed,
                    is ConnectionState.ConnectionLost -> {
                        CoasterPrimaryButton(
                            text = "重新连接",
                            onClick = { viewModel.retryConnect() },
                            leadingIcon = Icons.Rounded.Refresh
                        )
                        Spacer(modifier = Modifier.height(10.dp))
                        CoasterOutlinedButton(
                            text = if (uiState.isScanning) "停止扫描" else "扫描附近杯垫",
                            onClick = {
                                if (uiState.isScanning) viewModel.stopScan() else handleStartScan()
                            },
                            leadingIcon = if (uiState.isScanning) Icons.AutoMirrored.Rounded.BluetoothSearching else Icons.Rounded.Search
                        )
                    }

                    is ConnectionState.Disconnected -> {
                        CoasterPrimaryButton(
                            text = if (uiState.isScanning) "停止扫描" else "扫描附近杯垫",
                            onClick = {
                                if (uiState.isScanning) viewModel.stopScan() else handleStartScan()
                            },
                            leadingIcon = if (uiState.isScanning) Icons.AutoMirrored.Rounded.BluetoothSearching else Icons.Rounded.Search
                        )
                    }
                }
            }
        }

        // Scanned Device List Card (when scanning or devices discovered and not connected)
        if (!isConnected && (uiState.isScanning || uiState.scannedDevices.isNotEmpty())) {
            ScannedDevicesCard(
                isScanning = uiState.isScanning,
                devices = uiState.scannedDevices,
                isConnecting = isConnecting,
                onConnect = { device -> viewModel.connect(device) },
                onRescan = handleStartScan
            )
        }

        // Device Details Card (when connected)
        if (isConnected && deviceInfo != null) {
            DeviceDetailsCard(
                deviceInfo = deviceInfo,
                isRefreshing = uiState.isRefreshingInfo,
                onRefresh = { viewModel.refreshDeviceInfo() }
            )
        }

        Spacer(modifier = Modifier.height(12.dp))
    }
}

@Composable
private fun ModeTogglePill(
    isSimulated: Boolean,
    onToggle: (Boolean) -> Unit
) {
    Surface(
        shape = RoundedCornerShape(999.dp),
        color = if (isSimulated) CoasterWarningContainer else CoasterBlueContainer,
        border = BorderStroke(
            1.dp,
            if (isSimulated) CoasterWarningAmber.copy(alpha = 0.35f) else CoasterBluePrimary.copy(alpha = 0.25f)
        ),
        modifier = Modifier
            .clip(RoundedCornerShape(999.dp))
            .clickable { onToggle(!isSimulated) }
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 7.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(5.dp)
        ) {
            Icon(
                imageVector = if (isSimulated) Icons.Rounded.Sensors else Icons.Rounded.Bluetooth,
                contentDescription = null,
                tint = if (isSimulated) CoasterWarningAmber else CoasterBluePrimary,
                modifier = Modifier.size(15.dp)
            )
            Text(
                text = if (isSimulated) "模拟模式" else "真实蓝牙",
                style = MaterialTheme.typography.labelMedium.copy(
                    color = if (isSimulated) CoasterWarningAmber else CoasterBluePrimary,
                    fontWeight = FontWeight.SemiBold
                )
            )
        }
    }
}

@Composable
private fun ConnectionStatusBadge(connectionState: ConnectionState) {
    when (connectionState) {
        is ConnectionState.Connected -> StatusPill(
            text = "已连接",
            tone = StatusPillTone.Success,
            icon = Icons.Rounded.CheckCircle
        )
        is ConnectionState.Connecting -> StatusPill(
            text = "连接中...",
            tone = StatusPillTone.Primary,
            icon = Icons.AutoMirrored.Rounded.BluetoothSearching
        )
        is ConnectionState.ConnectionFailed -> StatusPill(
            text = "连接失败",
            tone = StatusPillTone.Error
        )
        is ConnectionState.ConnectionLost -> StatusPill(
            text = "连接已断开",
            tone = StatusPillTone.Error
        )
        is ConnectionState.Disconnected -> StatusPill(
            text = "未连接",
            tone = StatusPillTone.Neutral
        )
    }
}

@Composable
private fun CoasterIllustration(
    isConnected: Boolean,
    isConnecting: Boolean
) {
    val ringColor = when {
        isConnected -> CoasterBluePrimary
        isConnecting -> CoasterBlueLight
        else -> Color(0xFFC7D3EA)
    }
    val glowColor = when {
        isConnected -> CoasterBluePrimary.copy(alpha = 0.14f)
        isConnecting -> CoasterBlueLight.copy(alpha = 0.12f)
        else -> Color(0xFFE7EEF9)
    }

    Box(
        modifier = Modifier.size(156.dp),
        contentAlignment = Alignment.Center
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val w = size.width
            val h = size.height
            val cx = w / 2f

            // Outer ambient halo
            drawCircle(
                brush = Brush.radialGradient(
                    colors = listOf(glowColor, Color.Transparent),
                    center = Offset(cx, h * 0.56f),
                    radius = w * 0.5f
                ),
                radius = w * 0.5f,
                center = Offset(cx, h * 0.56f)
            )

            // Coaster base ellipse shadow
            drawOval(
                color = Color(0xFFD5E2F8),
                topLeft = Offset(w * 0.15f, h * 0.67f),
                size = Size(w * 0.70f, h * 0.22f)
            )

            // Coaster top disc
            drawOval(
                color = Color.White,
                topLeft = Offset(w * 0.17f, h * 0.63f),
                size = Size(w * 0.66f, h * 0.20f)
            )

            // Coaster glowing LED ring
            drawOval(
                color = ringColor,
                topLeft = Offset(w * 0.17f, h * 0.63f),
                size = Size(w * 0.66f, h * 0.20f),
                style = Stroke(width = 3.5.dp.toPx())
            )

            // Cup handle
            drawArc(
                color = Color(0xFFD8E4F8),
                startAngle = -65f,
                sweepAngle = 155f,
                useCenter = false,
                topLeft = Offset(w * 0.61f, h * 0.30f),
                size = Size(w * 0.21f, h * 0.24f),
                style = Stroke(width = 6.dp.toPx(), cap = StrokeCap.Round)
            )

            // Cup body
            val cupPath = Path().apply {
                moveTo(w * 0.30f, h * 0.22f)
                lineTo(w * 0.70f, h * 0.22f)
                lineTo(w * 0.66f, h * 0.66f)
                quadraticBezierTo(cx, h * 0.72f, w * 0.34f, h * 0.66f)
                close()
            }
            drawPath(
                path = cupPath,
                brush = Brush.verticalGradient(
                    colors = listOf(Color(0xFFFFFFFF), Color(0xFFEAF1FE)),
                    startY = h * 0.20f,
                    endY = h * 0.72f
                )
            )
            drawPath(
                path = cupPath,
                color = Color(0xFFCAD8F2),
                style = Stroke(width = 1.6.dp.toPx())
            )

            // Cup rim ellipse
            drawOval(
                color = Color(0xFFE4EEFD),
                topLeft = Offset(w * 0.30f, h * 0.18f),
                size = Size(w * 0.40f, h * 0.09f)
            )
            drawOval(
                color = Color(0xFFBACCEB),
                topLeft = Offset(w * 0.30f, h * 0.18f),
                size = Size(w * 0.40f, h * 0.09f),
                style = Stroke(width = 1.5.dp.toPx())
            )

            // Water droplet emblem on cup
            val dropPath = Path().apply {
                moveTo(cx, h * 0.36f)
                cubicTo(cx + w * 0.08f, h * 0.46f, cx + w * 0.07f, h * 0.55f, cx, h * 0.55f)
                cubicTo(cx - w * 0.07f, h * 0.55f, cx - w * 0.08f, h * 0.46f, cx, h * 0.36f)
                close()
            }
            drawPath(
                path = dropPath,
                color = if (isConnected) CoasterBluePrimary else Color(0xFF9EB3D8)
            )

            // Small status LED dot on front of coaster
            drawRoundRect(
                color = if (isConnected) CoasterSuccessGreen else Color(0xFFB3C0D9),
                topLeft = Offset(cx - 8.dp.toPx(), h * 0.79f),
                size = Size(16.dp.toPx(), 4.dp.toPx()),
                cornerRadius = CornerRadius(4.dp.toPx(), 4.dp.toPx())
            )
        }
    }
}

@Composable
private fun DeviceStatusRow(
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    iconTint: Color,
    label: String,
    value: String,
    valueColor: Color
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 13.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = iconTint,
                modifier = Modifier.size(19.dp)
            )
            Text(
                text = label,
                style = MaterialTheme.typography.bodyLarge.copy(color = CoasterTextSecondary)
            )
        }
        Spacer(modifier = Modifier.width(12.dp))
        Text(
            text = value,
            style = MaterialTheme.typography.bodyLarge.copy(
                color = valueColor,
                fontWeight = FontWeight.SemiBold
            ),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
    }
}

@Composable
private fun ScannedDevicesCard(
    isScanning: Boolean,
    devices: List<BleDevice>,
    isConnecting: Boolean,
    onConnect: (BleDevice) -> Unit,
    onRescan: () -> Unit
) {
    CoasterCard {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Text(
                    text = "附近的杯垫",
                    style = MaterialTheme.typography.titleMedium
                )
                if (isScanning) {
                    CircularProgressIndicator(
                        modifier = Modifier.size(15.dp),
                        color = CoasterBluePrimary,
                        strokeWidth = 2.dp
                    )
                }
            }
            if (!isScanning) {
                TextButton(onClick = onRescan) {
                    Text(
                        text = "重新扫描",
                        style = MaterialTheme.typography.labelLarge.copy(color = CoasterBluePrimary)
                    )
                }
            }
        }

        Spacer(modifier = Modifier.height(8.dp))

        if (devices.isEmpty()) {
            Text(
                text = if (isScanning) "正在搜索附近的智能水杯垫，请确保设备已开机..." else "暂未发现附近设备，请靠近杯垫后重试。",
                style = MaterialTheme.typography.bodyMedium,
                modifier = Modifier.padding(vertical = 8.dp)
            )
        } else {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                devices.forEach { device ->
                    Surface(
                        modifier = Modifier.fillMaxWidth(),
                        shape = RoundedCornerShape(14.dp),
                        color = Color(0xFFF6F9FF),
                        border = BorderStroke(1.dp, CoasterCardBorder)
                    ) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 14.dp, vertical = 12.dp),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Box(
                                modifier = Modifier
                                    .size(38.dp)
                                    .clip(CircleShape)
                                    .background(CoasterBlueContainer),
                                contentAlignment = Alignment.Center
                            ) {
                                Icon(
                                    imageVector = Icons.Rounded.Bluetooth,
                                    contentDescription = null,
                                    tint = CoasterBluePrimary,
                                    modifier = Modifier.size(20.dp)
                                )
                            }
                            Spacer(modifier = Modifier.width(12.dp))
                            Column(modifier = Modifier.weight(1f)) {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                                ) {
                                    Text(
                                        text = device.name,
                                        style = MaterialTheme.typography.titleMedium,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                    if (device.isSimulated) {
                                        StatusPill(text = "模拟", tone = StatusPillTone.Warning)
                                    }
                                }
                                Spacer(modifier = Modifier.height(2.dp))
                                Text(
                                    text = "${device.id} · 信号 ${device.rssi} dBm",
                                    style = MaterialTheme.typography.labelMedium.copy(
                                        color = CoasterTextSecondary
                                    ),
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                            }
                            Spacer(modifier = Modifier.width(8.dp))
                            Button(
                                onClick = { onConnect(device) },
                                enabled = !isConnecting,
                                shape = RoundedCornerShape(12.dp),
                                colors = ButtonDefaults.buttonColors(
                                    containerColor = CoasterBluePrimary,
                                    contentColor = Color.White
                                ),
                                contentPadding = PaddingValues(horizontal = 14.dp, vertical = 8.dp)
                            ) {
                                Text(
                                    text = "连接",
                                    style = MaterialTheme.typography.labelLarge.copy(
                                        fontWeight = FontWeight.SemiBold,
                                        color = Color.White
                                    )
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun DeviceDetailsCard(
    deviceInfo: DeviceInfo,
    isRefreshing: Boolean,
    onRefresh: () -> Unit
) {
    val totalBytes = deviceInfo.storageTotalBytes.coerceAtLeast(1L)
    val usedBytes = (deviceInfo.storageTotalBytes - deviceInfo.storageFreeBytes).coerceAtLeast(0L)
    val usedFraction = (usedBytes.toFloat() / totalBytes.toFloat()).coerceIn(0f, 1f)

    CoasterCard {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text(
                text = "设备详情",
                style = MaterialTheme.typography.titleMedium
            )
            val formattedVersion = if (deviceInfo.firmwareVersion.startsWith("v", ignoreCase = true)) {
                deviceInfo.firmwareVersion
            } else {
                "v${deviceInfo.firmwareVersion}"
            }
            Text(
                text = formattedVersion,
                style = MaterialTheme.typography.labelMedium.copy(
                    color = CoasterBluePrimary,
                    fontWeight = FontWeight.SemiBold
                )
            )
        }

        Spacer(modifier = Modifier.height(14.dp))

        DetailKeyValueRow(label = "设备标识", value = deviceInfo.deviceId)
        Spacer(modifier = Modifier.height(8.dp))
        DetailKeyValueRow(label = "固件版本", value = deviceInfo.firmwareVersion)
        DetailKeyValueRow(label = "运行状态", value = when (deviceInfo.runState) {
            "COUNTING" -> "计时中，剩余 ${deviceInfo.remainingSeconds / 60}:${(deviceInfo.remainingSeconds % 60).toString().padStart(2, '0')}"
            "ALERTING" -> "正在提醒喝水"
            else -> "待机"
        })
        DetailKeyValueRow(label = "机身温度", value = deviceInfo.internalTemperatureC?.let { "%.1f°C%s".format(it, if (deviceInfo.overheat) "（过热）" else "") } ?: "传感器未接或暂无读数")
        DetailKeyValueRow(label = "屏幕", value = if (deviceInfo.displayReady) "驱动就绪" else "等待面板初始化")
        DetailKeyValueRow(label = "资源存储", value = if (deviceInfo.resourceStorageReady) "外部 Flash 已挂载" else "未接外部 Flash，配置仍可保存")
        deviceInfo.weatherTemperatureC?.let { temperature ->
            DetailKeyValueRow(label = "城市天气", value = "${deviceInfo.weatherCity.orEmpty()} %.1f°C".format(temperature))
        }
        deviceInfo.humidityPercent?.let { humidity ->
            DetailKeyValueRow(label = "空气湿度", value = "%.0f%%".format(humidity))
        }
        Spacer(modifier = Modifier.height(8.dp))
        DetailKeyValueRow(
            label = "图片规格",
            value = "${deviceInfo.imageSpec.widthPx}×${deviceInfo.imageSpec.heightPx} ${deviceInfo.imageSpec.format.name}"
        )
        Spacer(modifier = Modifier.height(8.dp))
        DetailKeyValueRow(
            label = "音频规格",
            value = "${deviceInfo.audioSpec.sampleRateHz / 1000}kHz ${deviceInfo.audioSpec.bitsPerSample}bit · ${deviceInfo.audioSpec.channels}声道"
        )

        Spacer(modifier = Modifier.height(16.dp))
        HorizontalDivider(color = CoasterCardBorder)
        Spacer(modifier = Modifier.height(14.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                text = "存储空间",
                style = MaterialTheme.typography.bodyMedium.copy(
                    color = CoasterTextPrimary,
                    fontWeight = FontWeight.Medium
                )
            )
            Text(
                text = "可用 ${formatBytes(deviceInfo.storageFreeBytes)}",
                style = MaterialTheme.typography.labelMedium.copy(
                    color = CoasterBluePrimary,
                    fontWeight = FontWeight.SemiBold
                )
            )
        }
        Spacer(modifier = Modifier.height(8.dp))
        LinearProgressIndicator(
            progress = { usedFraction },
            modifier = Modifier
                .fillMaxWidth()
                .height(8.dp)
                .clip(RoundedCornerShape(999.dp)),
            color = CoasterBluePrimary,
            trackColor = Color(0xFFEAF0FC),
            strokeCap = StrokeCap.Round
        )
        Spacer(modifier = Modifier.height(6.dp))
        Text(
            text = "已用 ${formatBytes(usedBytes)} / 总计 ${formatBytes(deviceInfo.storageTotalBytes)}",
            style = MaterialTheme.typography.labelMedium.copy(color = CoasterTextSecondary)
        )

        Spacer(modifier = Modifier.height(16.dp))

        CoasterOutlinedButton(
            text = if (isRefreshing) "正在刷新..." else "刷新设备信息",
            onClick = onRefresh,
            isLoading = isRefreshing,
            leadingIcon = Icons.Rounded.Refresh
        )
    }
}

@Composable
private fun DetailKeyValueRow(
    label: String,
    value: String
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodyMedium
        )
        Text(
            text = value,
            style = MaterialTheme.typography.bodyMedium.copy(
                color = CoasterTextPrimary,
                fontWeight = FontWeight.Medium
            )
        )
    }
}
