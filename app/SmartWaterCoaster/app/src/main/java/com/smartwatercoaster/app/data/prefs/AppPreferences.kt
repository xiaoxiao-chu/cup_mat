package com.smartwatercoaster.app.data.prefs

import kotlinx.coroutines.flow.Flow

data class LastConnectedDevice(
    val id: String,
    val name: String
)

interface AppPreferences {
    val useSimulatedBle: Flow<Boolean>
    val lastConnectedDevice: Flow<LastConnectedDevice?>

    suspend fun setUseSimulatedBle(enabled: Boolean)
    suspend fun saveLastConnectedDevice(device: LastConnectedDevice)
    suspend fun clearLastConnectedDevice()
}
