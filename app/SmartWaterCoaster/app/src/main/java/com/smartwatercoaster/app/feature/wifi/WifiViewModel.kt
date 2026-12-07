package com.smartwatercoaster.app.feature.wifi

import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.viewModelScope
import com.smartwatercoaster.app.core.di.AppContainer
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.WifiProvisionRequest
import com.smartwatercoaster.app.core.model.WifiProvisionState
import com.smartwatercoaster.app.data.ble.BleManager
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

/**
 * Wi-Fi 配网页面状态。
 * 安全约束：覆写 toString 防止明文密码通过日志或崩溃堆栈泄露。
 */
data class WifiUiState(
    val isConnected: Boolean = false,
    val ssid: String = "",
    val password: String = "",
    val isPasswordVisible: Boolean = false,
    val wifi24GhzOnly: Boolean = true,
    val provisionState: WifiProvisionState = WifiProvisionState.Idle,
    val validationError: String? = null,
    val currentConnectedSsid: String? = null
) {
    val isProvisioning: Boolean
        get() = provisionState is WifiProvisionState.Sending ||
            provisionState is WifiProvisionState.Accepted ||
            provisionState is WifiProvisionState.Connecting ||
            provisionState is WifiProvisionState.Connected

    override fun toString(): String =
        "WifiUiState(isConnected=$isConnected, ssid='$ssid', password='***', " +
            "isPasswordVisible=$isPasswordVisible, wifi24GhzOnly=$wifi24GhzOnly, " +
            "provisionState=$provisionState, validationError=$validationError, " +
            "currentConnectedSsid=$currentConnectedSsid)"
}

class WifiViewModel(
    private val bleManager: BleManager
) : ViewModel() {

    private val _uiState = MutableStateFlow(WifiUiState())
    val uiState: StateFlow<WifiUiState> = _uiState.asStateFlow()

    private var provisionJob: Job? = null

    init {
        observeBleState()
    }

    private fun observeBleState() {
        viewModelScope.launch {
            bleManager.connectionState.collect { state ->
                val connected = state is ConnectionState.Connected
                val info = (state as? ConnectionState.Connected)?.deviceInfo
                _uiState.update { current ->
                    current.copy(
                        isConnected = connected,
                        wifi24GhzOnly = info?.capabilities?.wifi24GhzOnly ?: current.wifi24GhzOnly,
                        currentConnectedSsid = if (info?.wifiConnected == true) info.wifiSsid else if (!connected) null else current.currentConnectedSsid
                    )
                }
            }
        }
        viewModelScope.launch {
            bleManager.currentDeviceInfo.collect { info ->
                if (info != null) {
                    _uiState.update { current ->
                        current.copy(
                            wifi24GhzOnly = info.capabilities.wifi24GhzOnly,
                            currentConnectedSsid = if (info.wifiConnected) info.wifiSsid else null
                        )
                    }
                }
            }
        }
    }

    fun onSsidChange(value: String) {
        _uiState.update {
            it.copy(
                ssid = value,
                validationError = null
            )
        }
    }

    fun onPasswordChange(value: String) {
        _uiState.update {
            it.copy(
                password = value,
                validationError = null
            )
        }
    }

    fun togglePasswordVisibility() {
        _uiState.update { it.copy(isPasswordVisible = !it.isPasswordVisible) }
    }

    fun submitWifiConfig() {
        val current = _uiState.value
        if (!current.isConnected || bleManager.connectionState.value !is ConnectionState.Connected) {
            _uiState.update { it.copy(validationError = "设备未连接，请先连接智能水杯垫") }
            return
        }
        if (current.isProvisioning) return

        val trimmedSsid = current.ssid.trim()
        val rawPassword = current.password

        val validationMessage = validateInputs(trimmedSsid, rawPassword)
        if (validationMessage != null) {
            _uiState.update { it.copy(validationError = validationMessage) }
            return
        }

        val request = WifiProvisionRequest(
            ssid = trimmedSsid,
            password = rawPassword
        )

        provisionJob?.cancel()
        provisionJob = viewModelScope.launch {
            _uiState.update {
                it.copy(
                    validationError = null,
                    provisionState = WifiProvisionState.Sending
                )
            }
            var savedSsid: String? = null
            try {
                bleManager.provisionWifi(request).collect { state ->
                    _uiState.update { currentUi ->
                        currentUi.copy(
                            provisionState = state,
                            currentConnectedSsid = if (state is WifiProvisionState.Saved) {
                                state.ssid
                            } else {
                                currentUi.currentConnectedSsid
                            }
                        )
                    }
                    if (state is WifiProvisionState.Saved) {
                        savedSsid = state.ssid
                    }
                }
            } finally {
                // 安全约束：提交完成后立即清空内存中的明文密码，绝不留存或持久化
                _uiState.update {
                    it.copy(
                        password = "",
                        isPasswordVisible = false
                    )
                }
            }

            if (savedSsid != null) {
                bleManager.refreshDeviceInfo()
            }
        }
    }

    fun resetForReprovision() {
        provisionJob?.cancel()
        provisionJob = null
        _uiState.update {
            it.copy(
                password = "",
                isPasswordVisible = false,
                validationError = null,
                provisionState = WifiProvisionState.Idle
            )
        }
    }

    private fun validateInputs(ssid: String, password: String): String? {
        if (ssid.isBlank()) {
            return "请输入 Wi-Fi 名称（SSID）"
        }
        if (ssid.toByteArray(Charsets.UTF_8).size > MAX_SSID_UTF8_BYTES) {
            return "Wi-Fi 名称不能超过 32 字节"
        }
        if (password.isNotEmpty() && (password.length < MIN_PASSWORD_LENGTH || password.length > MAX_PASSWORD_LENGTH)) {
            return "Wi-Fi 密码需为 8-63 位字符（开放网络请留空）"
        }
        return null
    }

    override fun onCleared() {
        provisionJob?.cancel()
        _uiState.update { it.copy(password = "", isPasswordVisible = false) }
        super.onCleared()
    }

    companion object {
        private const val MAX_SSID_UTF8_BYTES = 32
        private const val MIN_PASSWORD_LENGTH = 8
        private const val MAX_PASSWORD_LENGTH = 63

        fun factory(container: AppContainer): ViewModelProvider.Factory =
            factory(bleManager = container.bleManager)

        fun factory(bleManager: BleManager): ViewModelProvider.Factory =
            object : ViewModelProvider.Factory {
                @Suppress("UNCHECKED_CAST")
                override fun <T : ViewModel> create(modelClass: Class<T>): T {
                    if (modelClass.isAssignableFrom(WifiViewModel::class.java)) {
                        return WifiViewModel(bleManager = bleManager) as T
                    }
                    throw IllegalArgumentException("Unknown ViewModel class: ${modelClass.name}")
                }
            }
    }
}
