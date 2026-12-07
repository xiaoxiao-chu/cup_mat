package com.smartwatercoaster.app.data.prefs

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map

private val Context.appPreferencesDataStore: DataStore<Preferences> by preferencesDataStore(
    name = "smart_water_coaster_prefs"
)

class DataStoreAppPreferences(
    private val context: Context
) : AppPreferences {

    private object Keys {
        val USE_SIMULATED_BLE = booleanPreferencesKey("use_simulated_ble")
        val LAST_DEVICE_ID = stringPreferencesKey("last_connected_device_id")
        val LAST_DEVICE_NAME = stringPreferencesKey("last_connected_device_name")
    }

    override val useSimulatedBle: Flow<Boolean> =
        context.appPreferencesDataStore.data.map { prefs ->
            prefs[Keys.USE_SIMULATED_BLE] ?: true
        }

    override val lastConnectedDevice: Flow<LastConnectedDevice?> =
        context.appPreferencesDataStore.data.map { prefs ->
            val id = prefs[Keys.LAST_DEVICE_ID]
            val name = prefs[Keys.LAST_DEVICE_NAME]
            if (!id.isNullOrBlank() && !name.isNullOrBlank()) {
                LastConnectedDevice(id = id, name = name)
            } else {
                null
            }
        }

    override suspend fun setUseSimulatedBle(enabled: Boolean) {
        context.appPreferencesDataStore.edit { prefs ->
            prefs[Keys.USE_SIMULATED_BLE] = enabled
        }
    }

    override suspend fun saveLastConnectedDevice(device: LastConnectedDevice) {
        context.appPreferencesDataStore.edit { prefs ->
            prefs[Keys.LAST_DEVICE_ID] = device.id
            prefs[Keys.LAST_DEVICE_NAME] = device.name
        }
    }

    override suspend fun clearLastConnectedDevice() {
        context.appPreferencesDataStore.edit { prefs ->
            prefs.remove(Keys.LAST_DEVICE_ID)
            prefs.remove(Keys.LAST_DEVICE_NAME)
        }
    }
}
