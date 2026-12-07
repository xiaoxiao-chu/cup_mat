package com.smartwatercoaster.app.feature.device

import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.viewModelScope
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.di.AppContainer
import com.smartwatercoaster.app.core.model.BleDevice
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.DeviceInfo
import com.smartwatercoaster.app.data.ble.BleManager
import com.smartwatercoaster.app.data.ble.FakeBleClient
import com.smartwatercoaster.app.data.prefs.AppPreferences
import com.smartwatercoaster.app.data.prefs.LastConnectedDevice
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

data class DeviceUiState(
    val isSimulatedMode: Boolean = true,
    val isScanning: Boolean = false,
    val scannedDevices: List<BleDevice> = emptyList(),
    val connectionState: ConnectionState = ConnectionState.Disconnected,
    val deviceInfo: DeviceInfo? = null,
    val errorMessage: String? = null,
    val statusBanner: String? = null,
    val isRefreshingInfo: Boolean = false,
    val lastConnectedDevice: LastConnectedDevice? = null
)

class DeviceViewModel(
    private val bleManager: BleManager,
    private val appPreferences: AppPreferences,
    private val fakeBleClient: FakeBleClient? = null
) : ViewModel() {

    private val _uiState = MutableStateFlow(
        DeviceUiState(
            isSimulatedMode = bleManager.isSimulatedMode.value,
            isScanning = bleManager.isScanning.value,
            scannedDevices = bleManager.scannedDevices.value,
            connectionState = bleManager.connectionState.value,
            deviceInfo = bleManager.currentDeviceInfo.value
        )
    )
    val uiState: StateFlow<DeviceUiState> = _uiState.asStateFlow()

    private var lastAttemptedDevice: BleDevice? = null

    init {
        observeBleState()
        observePreferences()
    }

    private fun observeBleState() {
        viewModelScope.launch {
            bleManager.isSimulatedMode.collect { simulated ->
                _uiState.update { it.copy(isSimulatedMode = simulated) }
            }
        }
        viewModelScope.launch {
            bleManager.isScanning.collect { scanning ->
                _uiState.update { it.copy(isScanning = scanning) }
            }
        }
        viewModelScope.launch {
            bleManager.scannedDevices.collect { devices ->
                _uiState.update { it.copy(scannedDevices = devices) }
            }
        }
        viewModelScope.launch {
            bleManager.connectionState.collect { state ->
                val banner = when (state) {
                    is ConnectionState.Disconnected -> null
                    is ConnectionState.Connecting -> "正在连接 ${state.device.name}..."
                    is ConnectionState.Connected -> "已连接 ${state.deviceInfo.deviceName}"
                    is ConnectionState.ConnectionFailed -> "连接失败：${state.reason}"
                    is ConnectionState.ConnectionLost -> "连接已断开：${state.reason}"
                }
                val infoFromState = (state as? ConnectionState.Connected)?.deviceInfo
                _uiState.update { current ->
                    current.copy(
                        connectionState = state,
                        deviceInfo = infoFromState ?: if (state is ConnectionState.Connected) current.deviceInfo else null,
                        statusBanner = banner
                    )
                }
            }
        }
        viewModelScope.launch {
            bleManager.currentDeviceInfo.collect { info ->
                _uiState.update { it.copy(deviceInfo = info) }
            }
        }
    }

    private fun observePreferences() {
        viewModelScope.launch {
            appPreferences.lastConnectedDevice.collect { lastDevice ->
                _uiState.update { it.copy(lastConnectedDevice = lastDevice) }
            }
        }
    }

    fun setSimulatedMode(enabled: Boolean) {
        viewModelScope.launch {
            _uiState.update { it.copy(errorMessage = null) }
            appPreferences.setUseSimulatedBle(enabled)
            bleManager.setSimulatedMode(enabled)
        }
    }

    fun startScan() {
        viewModelScope.launch {
            _uiState.update { it.copy(errorMessage = null) }
            when (val result = bleManager.startScan()) {
                is AppResult.Success -> Unit
                is AppResult.Error -> {
                    _uiState.update { it.copy(errorMessage = result.error.message) }
                }
            }
        }
    }

    fun stopScan() {
        viewModelScope.launch {
            bleManager.stopScan()
        }
    }

    fun connect(device: BleDevice) {
        lastAttemptedDevice = device
        viewModelScope.launch {
            _uiState.update { it.copy(errorMessage = null) }
            when (val result = bleManager.connect(device)) {
                is AppResult.Success -> {
                    val resolvedName = result.data.deviceName.ifBlank { device.name }
                    appPreferences.saveLastConnectedDevice(
                        LastConnectedDevice(id = device.id, name = resolvedName)
                    )
                }
                is AppResult.Error -> {
                    _uiState.update { it.copy(errorMessage = result.error.message) }
                }
            }
        }
    }

    fun disconnect() {
        viewModelScope.launch {
            _uiState.update { it.copy(errorMessage = null) }
            bleManager.disconnect()
        }
    }

    fun retryConnect() {
        val currentState = _uiState.value.connectionState
        val targetDevice: BleDevice? = when (currentState) {
            is ConnectionState.ConnectionLost -> currentState.device
            is ConnectionState.ConnectionFailed -> currentState.device
            else -> null
        } ?: lastAttemptedDevice ?: _uiState.value.lastConnectedDevice?.let { saved ->
            BleDevice(
                id = saved.id,
                name = saved.name,
                rssi = -55,
                isSimulated = _uiState.value.isSimulatedMode
            )
        }

        if (targetDevice != null) {
            connect(targetDevice)
        } else {
            startScan()
        }
    }

    fun refreshDeviceInfo() {
        if (_uiState.value.connectionState !is ConnectionState.Connected) {
            _uiState.update { it.copy(errorMessage = "设备未连接，无法刷新设备信息") }
            return
        }
        viewModelScope.launch {
            _uiState.update { it.copy(isRefreshingInfo = true, errorMessage = null) }
            when (val result = bleManager.refreshDeviceInfo()) {
                is AppResult.Success -> {
                    _uiState.update { it.copy(isRefreshingInfo = false, deviceInfo = result.data) }
                }
                is AppResult.Error -> {
                    _uiState.update {
                        it.copy(
                            isRefreshingInfo = false,
                            errorMessage = result.error.message
                        )
                    }
                }
            }
        }
    }

    fun simulateDisconnect() {
        if (!bleManager.isSimulatedMode.value || fakeBleClient == null) return
        viewModelScope.launch {
            fakeBleClient.simulateUnexpectedDisconnect()
        }
    }

    fun clearError() {
        _uiState.update { it.copy(errorMessage = null) }
    }

    companion object {
        fun factory(container: AppContainer): ViewModelProvider.Factory =
            factory(
                bleManager = container.bleManager,
                appPreferences = container.appPreferences,
                fakeBleClient = container.fakeBleClient
            )

        fun factory(
            bleManager: BleManager,
            appPreferences: AppPreferences,
            fakeBleClient: FakeBleClient? = null
        ): ViewModelProvider.Factory = object : ViewModelProvider.Factory {
            @Suppress("UNCHECKED_CAST")
            override fun <T : ViewModel> create(modelClass: Class<T>): T {
                if (modelClass.isAssignableFrom(DeviceViewModel::class.java)) {
                    return DeviceViewModel(
                        bleManager = bleManager,
                        appPreferences = appPreferences,
                        fakeBleClient = fakeBleClient
                    ) as T
                }
                throw IllegalArgumentException("Unknown ViewModel class: ${modelClass.name}")
            }
        }
    }
}
