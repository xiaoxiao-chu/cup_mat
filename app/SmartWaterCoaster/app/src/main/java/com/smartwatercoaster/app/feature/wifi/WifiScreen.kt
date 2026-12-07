package com.smartwatercoaster.app.feature.wifi

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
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
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.ErrorOutline
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Visibility
import androidx.compose.material.icons.rounded.VisibilityOff
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import com.smartwatercoaster.app.core.model.WifiProvisionState
import com.smartwatercoaster.app.core.ui.components.CoasterCard
import com.smartwatercoaster.app.core.ui.components.CoasterPrimaryButton
import com.smartwatercoaster.app.core.ui.components.DisconnectedGuideCard
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterBluePrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterCardBorder
import com.smartwatercoaster.app.core.ui.theme.CoasterErrorContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterErrorRed
import com.smartwatercoaster.app.core.ui.theme.CoasterSuccessContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterSuccessGreen
import com.smartwatercoaster.app.core.ui.theme.CoasterSurfaceWhite
import com.smartwatercoaster.app.core.ui.theme.CoasterTextPrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterTextSecondary

@Composable
fun WifiScreen(
    viewModel: WifiViewModel,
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
        Column {
            Text(
                text = "Wi-Fi配网",
                style = MaterialTheme.typography.headlineLarge
            )
            Spacer(modifier = Modifier.height(4.dp))
            Text(
                text = "通过蓝牙将网络配置安全发送至杯垫。",
                style = MaterialTheme.typography.bodyMedium
            )
        }

        if (!uiState.isConnected) {
            DisconnectedGuideCard(
                onGoToDevice = onGoToDevice,
                title = "请先连接智能水杯垫",
                description = "Wi-Fi 配网需通过已连接的蓝牙通道下发，请先前往设备页完成连接。"
            )
            return@Column
        }

        // Main Config Card
        CoasterCard(
            contentPadding = PaddingValues(horizontal = 20.dp, vertical = 24.dp)
        ) {
            Column(
                modifier = Modifier.fillMaxWidth(),
                horizontalAlignment = Alignment.CenterHorizontally
            ) {
                // Centered light-blue Wi-Fi badge
                Box(
                    modifier = Modifier
                        .size(64.dp)
                        .clip(CircleShape)
                        .background(CoasterBlueContainer),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Wifi,
                        contentDescription = null,
                        tint = CoasterBluePrimary,
                        modifier = Modifier.size(32.dp)
                    )
                }

                Spacer(modifier = Modifier.height(22.dp))

                // SSID Input
                Column(modifier = Modifier.fillMaxWidth()) {
                    Text(
                        text = "网络名称",
                        style = MaterialTheme.typography.labelLarge.copy(
                            color = CoasterTextPrimary,
                            fontWeight = FontWeight.SemiBold
                        )
                    )
                    Spacer(modifier = Modifier.height(8.dp))
                    OutlinedTextField(
                        value = uiState.ssid,
                        onValueChange = { viewModel.onSsidChange(it) },
                        modifier = Modifier.fillMaxWidth(),
                        enabled = !uiState.isProvisioning,
                        singleLine = true,
                        placeholder = {
                            Text(
                                text = "输入 Wi-Fi 名称",
                                style = MaterialTheme.typography.bodyLarge.copy(
                                    color = CoasterTextSecondary.copy(alpha = 0.65f)
                                )
                            )
                        },
                        shape = RoundedCornerShape(14.dp),
                        colors = OutlinedTextFieldDefaults.colors(
                            focusedBorderColor = CoasterBluePrimary,
                            unfocusedBorderColor = CoasterCardBorder,
                            focusedContainerColor = Color(0xFFF9FBFF),
                            unfocusedContainerColor = Color(0xFFF9FBFF),
                            disabledContainerColor = Color(0xFFF3F6FC),
                            focusedTextColor = CoasterTextPrimary,
                            unfocusedTextColor = CoasterTextPrimary
                        ),
                        keyboardOptions = KeyboardOptions(
                            keyboardType = KeyboardType.Text,
                            imeAction = ImeAction.Next
                        )
                    )
                }

                Spacer(modifier = Modifier.height(16.dp))

                // Password Input
                Column(modifier = Modifier.fillMaxWidth()) {
                    Text(
                        text = "Wi-Fi密码",
                        style = MaterialTheme.typography.labelLarge.copy(
                            color = CoasterTextPrimary,
                            fontWeight = FontWeight.SemiBold
                        )
                    )
                    Spacer(modifier = Modifier.height(8.dp))
                    OutlinedTextField(
                        value = uiState.password,
                        onValueChange = { viewModel.onPasswordChange(it) },
                        modifier = Modifier.fillMaxWidth(),
                        enabled = !uiState.isProvisioning,
                        singleLine = true,
                        placeholder = {
                            Text(
                                text = "输入密码（开放网络可留空）",
                                style = MaterialTheme.typography.bodyLarge.copy(
                                    color = CoasterTextSecondary.copy(alpha = 0.65f)
                                )
                            )
                        },
                        visualTransformation = if (uiState.isPasswordVisible) {
                            VisualTransformation.None
                        } else {
                            PasswordVisualTransformation()
                        },
                        trailingIcon = {
                            IconButton(
                                onClick = { viewModel.togglePasswordVisibility() },
                                enabled = !uiState.isProvisioning
                            ) {
                                Icon(
                                    imageVector = if (uiState.isPasswordVisible) {
                                        Icons.Rounded.VisibilityOff
                                    } else {
                                        Icons.Rounded.Visibility
                                    },
                                    contentDescription = if (uiState.isPasswordVisible) "隐藏密码" else "显示密码",
                                    tint = CoasterTextSecondary
                                )
                            }
                        },
                        shape = RoundedCornerShape(14.dp),
                        colors = OutlinedTextFieldDefaults.colors(
                            focusedBorderColor = CoasterBluePrimary,
                            unfocusedBorderColor = CoasterCardBorder,
                            focusedContainerColor = Color(0xFFF9FBFF),
                            unfocusedContainerColor = Color(0xFFF9FBFF),
                            disabledContainerColor = Color(0xFFF3F6FC),
                            focusedTextColor = CoasterTextPrimary,
                            unfocusedTextColor = CoasterTextPrimary
                        ),
                        keyboardOptions = KeyboardOptions(
                            keyboardType = KeyboardType.Password,
                            imeAction = ImeAction.Done
                        )
                    )
                }

                Spacer(modifier = Modifier.height(10.dp))

                // 2.4GHz hint & validation error
                Column(
                    modifier = Modifier.fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    if (uiState.wifi24GhzOnly) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(6.dp)
                        ) {
                            Icon(
                                imageVector = Icons.Rounded.Info,
                                contentDescription = null,
                                tint = CoasterTextSecondary,
                                modifier = Modifier.size(15.dp)
                            )
                            Text(
                                text = "请选择2.4GHz网络。",
                                style = MaterialTheme.typography.bodyMedium
                            )
                        }
                    }

                    if (uiState.validationError != null) {
                        Text(
                            text = uiState.validationError!!,
                            style = MaterialTheme.typography.bodyMedium.copy(
                                color = CoasterErrorRed,
                                fontWeight = FontWeight.Medium
                            )
                        )
                    }
                }

                Spacer(modifier = Modifier.height(22.dp))

                CoasterPrimaryButton(
                    text = if (uiState.isProvisioning) "正在配网..." else "连接网络",
                    onClick = { viewModel.submitWifiConfig() },
                    enabled = !uiState.isProvisioning,
                    isLoading = uiState.isProvisioning
                )
            }
        }

        // Bottom Status Card
        WifiStatusCard(
            provisionState = uiState.provisionState,
            currentConnectedSsid = uiState.currentConnectedSsid,
            onReprovision = { viewModel.resetForReprovision() }
        )

        Spacer(modifier = Modifier.height(12.dp))
    }
}

@Composable
private fun WifiStatusCard(
    provisionState: WifiProvisionState,
    currentConnectedSsid: String?,
    onReprovision: () -> Unit
) {
    val isSaved = provisionState is WifiProvisionState.Saved
    val isFailed = provisionState is WifiProvisionState.Failed
    val isInProgress = provisionState is WifiProvisionState.Sending ||
        provisionState is WifiProvisionState.Accepted ||
        provisionState is WifiProvisionState.Connecting ||
        provisionState is WifiProvisionState.Connected

    val borderColor = when {
        isSaved -> CoasterSuccessGreen.copy(alpha = 0.28f)
        isFailed -> CoasterErrorRed.copy(alpha = 0.28f)
        else -> CoasterCardBorder
    }

    val containerColor = when {
        isSaved -> CoasterSuccessContainer.copy(alpha = 0.55f)
        isFailed -> CoasterErrorContainer.copy(alpha = 0.65f)
        else -> CoasterSurfaceWhite
    }

    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(20.dp),
        color = containerColor,
        shadowElevation = if (isSaved || isFailed) 0.dp else 2.dp,
        border = BorderStroke(1.dp, borderColor)
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 18.dp, vertical = 16.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            when {
                isInProgress -> {
                    CircularProgressIndicator(
                        modifier = Modifier.size(22.dp),
                        color = CoasterBluePrimary,
                        strokeWidth = 2.4.dp
                    )
                }
                isSaved -> {
                    Icon(
                        imageVector = Icons.Rounded.CheckCircle,
                        contentDescription = null,
                        tint = CoasterSuccessGreen,
                        modifier = Modifier.size(24.dp)
                    )
                }
                isFailed -> {
                    Icon(
                        imageVector = Icons.Rounded.ErrorOutline,
                        contentDescription = null,
                        tint = CoasterErrorRed,
                        modifier = Modifier.size(24.dp)
                    )
                }
                !currentConnectedSsid.isNullOrBlank() -> {
                    Icon(
                        imageVector = Icons.Rounded.CheckCircle,
                        contentDescription = null,
                        tint = CoasterSuccessGreen,
                        modifier = Modifier.size(22.dp)
                    )
                }
                else -> {
                    Icon(
                        imageVector = Icons.Rounded.Wifi,
                        contentDescription = null,
                        tint = CoasterTextSecondary,
                        modifier = Modifier.size(22.dp)
                    )
                }
            }

            Spacer(modifier = Modifier.width(12.dp))

            Column(modifier = Modifier.weight(1f)) {
                val (title, subtitle) = when (provisionState) {
                    is WifiProvisionState.Idle -> {
                        if (!currentConnectedSsid.isNullOrBlank()) {
                            "已连接 · $currentConnectedSsid" to "杯垫当前已接入该 Wi-Fi 网络"
                        } else {
                            "等待配网" to "请填写网络信息并提交给杯垫"
                        }
                    }
                    is WifiProvisionState.Sending ->
                        "正在通过蓝牙发送网络配置..." to "请保持手机与杯垫靠近"
                    is WifiProvisionState.Accepted ->
                        "杯垫已接收配置，准备连接路由器..." to "即将开始接入目标 Wi-Fi"
                    is WifiProvisionState.Connecting ->
                        "杯垫正在连接路由器，请稍候..." to "正在验证网络并获取 IP"
                    is WifiProvisionState.Connected -> {
                        val ipHint = provisionState.ipAddress?.let { "IP: $it" } ?: "正在持久化保存配置"
                        "杯垫已连接路由器，正在保存配置..." to ipHint
                    }
                    is WifiProvisionState.Saved ->
                        "已连接 · 配置已保存" to "当前网络：${provisionState.ssid}"
                    is WifiProvisionState.Failed ->
                        "配网失败" to provisionState.reason
                }

                Text(
                    text = title,
                    style = MaterialTheme.typography.titleMedium.copy(
                        color = when {
                            isSaved -> CoasterSuccessGreen
                            isFailed -> CoasterErrorRed
                            else -> CoasterTextPrimary
                        }
                    )
                )
                Spacer(modifier = Modifier.height(2.dp))
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodyMedium.copy(
                        color = if (isFailed) CoasterErrorRed.copy(alpha = 0.85f) else CoasterTextSecondary
                    )
                )
            }

            if (isSaved || isFailed) {
                Spacer(modifier = Modifier.width(8.dp))
                TextButton(onClick = onReprovision) {
                    Text(
                        text = "重新配网",
                        style = MaterialTheme.typography.labelLarge.copy(
                            color = CoasterBluePrimary,
                            fontWeight = FontWeight.SemiBold
                        )
                    )
                }
            }
        }
    }
}
