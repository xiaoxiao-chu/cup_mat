package com.smartwatercoaster.app.feature.settings

import java.nio.charset.StandardCharsets
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.viewModelScope
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.di.AppContainer
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.ReminderConfig
import com.smartwatercoaster.app.data.ble.BleManager
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

data class SettingsUiState(
    val isConnected: Boolean = false,
    val isLoading: Boolean = false,
    val isSaving: Boolean = false,
    val savedMinutes: Int? = null,
    val draftMinutes: Int = 45,
    val volume: Int = 80,
    val brightness: Int = 60,
    val lightMode: Int = 2,
    val nightEnabled: Boolean = true,
    val city: String = "武汉",
    val minMinutes: Int = 5,
    val maxMinutes: Int = 180,
    val stepMinutes: Int = 5,
    val quickPresets: List<Int> = DEFAULT_PRESETS,
    val feedbackMessage: String? = null,
    val isSuccessFeedback: Boolean = false,
    val errorMessage: String? = null
) {
    companion object {
        val DEFAULT_PRESETS: List<Int> = listOf(15, 30, 45, 60)
    }
}

class SettingsViewModel(
    private val bleManager: BleManager
) : ViewModel() {

    private val _uiState = MutableStateFlow(SettingsUiState())
    val uiState: StateFlow<SettingsUiState> = _uiState.asStateFlow()

    private var lastLoadedDeviceId: String? = null

    init {
        observeConnection()
    }

    private fun observeConnection() {
        viewModelScope.launch {
            bleManager.connectionState.collect { state ->
                when (state) {
                    is ConnectionState.Connected -> {
                        val caps = state.deviceInfo.capabilities
                        val min = caps.minReminderMinutes.coerceAtLeast(1)
                        val max = caps.maxReminderMinutes.coerceAtLeast(min)
                        val step = caps.reminderStepMinutes.coerceAtLeast(1)
                        val presets = SettingsUiState.DEFAULT_PRESETS
                            .map { preset ->
                                val clamped = preset.coerceIn(min, max)
                                val steps = ((clamped - min) + step / 2) / step
                                (min + steps * step).coerceIn(min, max)
                            }
                            .distinct()

                        val shouldAutoLoad = lastLoadedDeviceId != state.device.id || !_uiState.value.isConnected
                        lastLoadedDeviceId = state.device.id

                        _uiState.update { current ->
                            current.copy(
                                isConnected = true,
                                minMinutes = min,
                                maxMinutes = max,
                                stepMinutes = step,
                                quickPresets = presets,
                                draftMinutes = current.draftMinutes.coerceIn(min, max)
                            )
                        }

                        if (shouldAutoLoad) {
                            loadCurrentReminder()
                        }
                    }

                    else -> {
                        lastLoadedDeviceId = null
                        _uiState.update { current ->
                            current.copy(
                                isConnected = false,
                                isLoading = false,
                                isSaving = false
                            )
                        }
                    }
                }
            }
        }
    }

    fun loadCurrentReminder() {
        if (bleManager.connectionState.value !is ConnectionState.Connected) {
            _uiState.update { it.copy(errorMessage = "设备未连接，无法读取提醒设置") }
            return
        }
        viewModelScope.launch {
            _uiState.update { it.copy(isLoading = true, errorMessage = null) }
            when (val result = bleManager.readReminderConfig()) {
                is AppResult.Success -> {
                    val actual = result.data.intervalMinutes
                    _uiState.update { current ->
                        current.copy(
                            isLoading = false,
                            savedMinutes = actual,
                            volume = result.data.volume, brightness = result.data.brightness,
                            lightMode = result.data.lightMode, nightEnabled = result.data.nightEnabled, city = result.data.city,
                            draftMinutes = actual.coerceIn(current.minMinutes, current.maxMinutes),
                            errorMessage = null
                        )
                    }
                }
                is AppResult.Error -> {
                    _uiState.update {
                        it.copy(
                            isLoading = false,
                            errorMessage = result.error.message
                        )
                    }
                }
            }
        }
    }

    fun updateDraftMinutes(minutes: Int) {
        _uiState.update { current ->
            val clamped = minutes.coerceIn(current.minMinutes, current.maxMinutes)
            current.copy(
                draftMinutes = clamped,
                feedbackMessage = null,
                isSuccessFeedback = false,
                errorMessage = null
            )
        }
    }

    fun updateVolume(value: Int) { _uiState.update { it.copy(volume = value.coerceIn(0, 100), feedbackMessage = null) } }
    fun updateBrightness(value: Int) { _uiState.update { it.copy(brightness = value.coerceIn(0, 100), feedbackMessage = null) } }
    fun updateLightMode(value: Int) { _uiState.update { it.copy(lightMode = value.coerceIn(0, 4), feedbackMessage = null) } }
    fun updateNightEnabled(value: Boolean) { _uiState.update { it.copy(nightEnabled = value, feedbackMessage = null) } }
    fun updateCity(value: String) { _uiState.update { it.copy(city = value, feedbackMessage = null) } }

    fun saveReminder() {
        val current = _uiState.value
        if (!current.isConnected || bleManager.connectionState.value !is ConnectionState.Connected) {
            _uiState.update {
                it.copy(
                    errorMessage = "设备未连接，无法保存提醒设置",
                    feedbackMessage = null,
                    isSuccessFeedback = false
                )
            }
            return
        }
        if (current.isSaving) return

        if (current.city.isBlank() || current.city.toByteArray(StandardCharsets.UTF_8).size > 32 || current.city.any { it == '\n' || it == '\r' }) {
            _uiState.update { it.copy(errorMessage = "城市名称须为1~32字节") }; return
        }
        val targetMinutes = current.draftMinutes
        if (targetMinutes !in current.minMinutes..current.maxMinutes) {
            _uiState.update {
                it.copy(
                    errorMessage = "提醒时长需在 ${current.minMinutes}-${current.maxMinutes} 分钟之间",
                    feedbackMessage = null,
                    isSuccessFeedback = false
                )
            }
            return
        }
        if ((targetMinutes - current.minMinutes) % current.stepMinutes != 0) {
            _uiState.update {
                it.copy(
                    errorMessage = "提醒时长需符合 ${current.stepMinutes} 分钟步长要求",
                    feedbackMessage = null,
                    isSuccessFeedback = false
                )
            }
            return
        }

        viewModelScope.launch {
            // 严格遵守：仅在设备返回写入 ACK 后才显示成功
            _uiState.update {
                it.copy(
                    isSaving = true,
                    feedbackMessage = null,
                    isSuccessFeedback = false,
                    errorMessage = null
                )
            }
            when (val result = bleManager.writeReminderConfig(ReminderConfig(intervalMinutes = targetMinutes, volume = current.volume, brightness = current.brightness, lightMode = current.lightMode, nightEnabled = current.nightEnabled, city = current.city.trim()))) {
                is AppResult.Success -> {
                    val confirmedMinutes = result.data.intervalMinutes
                    _uiState.update { state ->
                        state.copy(
                            isSaving = false,
                            savedMinutes = confirmedMinutes,
                            draftMinutes = confirmedMinutes.coerceIn(state.minMinutes, state.maxMinutes),
                            isSuccessFeedback = true,
                            feedbackMessage = "设置已保存；${confirmedMinutes} 分钟从下一轮计时生效",
                            errorMessage = null
                        )
                    }
                }
                is AppResult.Error -> {
                    _uiState.update { state ->
                        state.copy(
                            isSaving = false,
                            isSuccessFeedback = false,
                            feedbackMessage = null,
                            errorMessage = result.error.message
                        )
                    }
                }
            }
        }
    }

    fun clearFeedback() {
        _uiState.update {
            it.copy(
                feedbackMessage = null,
                isSuccessFeedback = false,
                errorMessage = null
            )
        }
    }

    companion object {
        fun factory(container: AppContainer): ViewModelProvider.Factory =
            factory(bleManager = container.bleManager)

        fun factory(bleManager: BleManager): ViewModelProvider.Factory =
            object : ViewModelProvider.Factory {
                @Suppress("UNCHECKED_CAST")
                override fun <T : ViewModel> create(modelClass: Class<T>): T {
                    if (modelClass.isAssignableFrom(SettingsViewModel::class.java)) {
                        return SettingsViewModel(bleManager = bleManager) as T
                    }
                    throw IllegalArgumentException("Unknown ViewModel class: ${modelClass.name}")
                }
            }
    }
}
