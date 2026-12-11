package com.smartwatercoaster.app.feature

import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.BleDevice
import com.smartwatercoaster.app.core.model.WifiProvisionState
import com.smartwatercoaster.app.data.ble.BleProtocolConfig
import com.smartwatercoaster.app.data.ble.DefaultBleManager
import com.smartwatercoaster.app.data.ble.FakeBleClient
import com.smartwatercoaster.app.data.ble.FakeBleFaultConfig
import com.smartwatercoaster.app.feature.settings.SettingsViewModel
import com.smartwatercoaster.app.feature.wifi.WifiUiState
import com.smartwatercoaster.app.feature.wifi.WifiViewModel
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExecutorCoroutineDispatcher
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.setMain
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.util.concurrent.Executors

@OptIn(ExperimentalCoroutinesApi::class)
class ViewModelBehaviorTest {

    private lateinit var mainDispatcher: ExecutorCoroutineDispatcher
    private lateinit var testScope: CoroutineScope
    private lateinit var fakeClient: FakeBleClient
    private lateinit var bleManager: DefaultBleManager

    @Before
    fun setUp() {
        mainDispatcher = Executors.newSingleThreadExecutor().asCoroutineDispatcher()
        Dispatchers.setMain(mainDispatcher)

        testScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
        val protocolConfig = BleProtocolConfig(commandTimeoutMs = 2_000L)
        fakeClient = FakeBleClient(
            config = protocolConfig,
            ioDelayMs = 5L,
            faultConfig = FakeBleFaultConfig(wifiProvisionDelayMs = 15L),
            scope = testScope
        )
        bleManager = DefaultBleManager(
            realClient = fakeClient,
            fakeClient = fakeClient,
            protocolConfig = protocolConfig,
            initialSimulatedMode = true,
            scope = testScope
        )
    }

    @After
    fun tearDown() {
        runBlocking {
            bleManager.disconnect()
        }
        testScope.cancel()
        Dispatchers.resetMain()
        mainDispatcher.close()
    }

    @Test
    fun settingsViewModel_doesNotShowSuccessOnReject_andUpdatesSavedMinutesOnAck() = runBlocking {
        connectSimulatedCoaster()

        val vm = SettingsViewModel(bleManager)
        withTimeout(2_000L) {
            vm.uiState.first { it.isConnected && it.savedMinutes == 45 }
        }

        // Inject device rejection
        fakeClient.faultConfig = fakeClient.faultConfig.copy(failReminderSave = true)
        vm.updateDraftMinutes(60)
        vm.saveReminder()

        val failedState = withTimeout(2_000L) {
            vm.uiState.first { !it.isSaving && it.errorMessage != null }
        }
        assertFalse(failedState.isSuccessFeedback)
        assertNull(failedState.feedbackMessage)
        assertEquals(45, failedState.savedMinutes)
        assertNotNull(failedState.errorMessage)

        // Disable fault and save again -> ACK updates savedMinutes
        fakeClient.faultConfig = fakeClient.faultConfig.copy(failReminderSave = false)
        vm.updateDraftMinutes(45)
        vm.saveReminder()

        val successState = withTimeout(2_000L) {
            vm.uiState.first { !it.isSaving && it.isSuccessFeedback }
        }
        assertEquals(45, successState.savedMinutes)
        assertEquals(45, successState.draftMinutes)
        assertNull(successState.errorMessage)
        assertNotNull(successState.feedbackMessage)
    }

    @Test
    fun wifiViewModel_validatesSsidAndPasswordInputs() = runBlocking {
        connectSimulatedCoaster()

        val vm = WifiViewModel(bleManager)
        withTimeout(2_000L) {
            vm.uiState.first { it.isConnected }
        }

        // Blank SSID
        vm.onSsidChange("   ")
        vm.onPasswordChange("ValidPass123")
        vm.submitWifiConfig()
        assertNotNull(vm.uiState.value.validationError)
        assertEquals(WifiProvisionState.Idle, vm.uiState.value.provisionState)

        // SSID > 32 UTF-8 bytes
        vm.onSsidChange("A".repeat(33))
        vm.submitWifiConfig()
        assertNotNull(vm.uiState.value.validationError)
        assertEquals(WifiProvisionState.Idle, vm.uiState.value.provisionState)

        // Short password (< 8 chars)
        vm.onSsidChange("Home_2.4G")
        vm.onPasswordChange("short77")
        vm.submitWifiConfig()
        assertNotNull(vm.uiState.value.validationError)
        assertEquals(WifiProvisionState.Idle, vm.uiState.value.provisionState)
    }

    @Test
    fun wifiViewModel_clearsPasswordImmediatelyAfterSuccessAndFailure() = runBlocking {
        connectSimulatedCoaster()

        val vm = WifiViewModel(bleManager)
        withTimeout(2_000L) {
            vm.uiState.first { it.isConnected }
        }

        // 1. Success flow clears password
        vm.onSsidChange("Home_2.4G")
        vm.onPasswordChange("SecretPass2026")
        vm.togglePasswordVisibility()
        assertTrue(vm.uiState.value.isPasswordVisible)

        vm.submitWifiConfig()

        val savedState = withTimeout(3_000L) {
            vm.uiState.first { it.provisionState is WifiProvisionState.Saved && it.password.isEmpty() }
        }
        assertEquals("", savedState.password)
        assertFalse(savedState.isPasswordVisible)
        assertEquals("Home_2.4G", savedState.currentConnectedSsid)

        // 2. Failure flow also clears password
        vm.resetForReprovision()
        vm.onSsidChange("FAIL_WIFI")
        vm.onPasswordChange("AnotherSecret99")
        vm.togglePasswordVisibility()
        vm.submitWifiConfig()

        val failedState = withTimeout(3_000L) {
            vm.uiState.first { it.provisionState is WifiProvisionState.Failed && it.password.isEmpty() }
        }
        assertEquals("", failedState.password)
        assertFalse(failedState.isPasswordVisible)
    }

    @Test
    fun wifiUiState_toString_redactsPassword() {
        val state = WifiUiState(
            isConnected = true,
            ssid = "Office_2.4G",
            password = "UltraSecretPassword123!"
        )
        val rendered = state.toString()

        assertFalse("WifiUiState.toString must redact password", rendered.contains("UltraSecretPassword123!"))
        assertTrue("WifiUiState.toString should contain masked placeholder", rendered.contains("password='***'"))
        assertTrue("WifiUiState.toString should preserve SSID", rendered.contains("Office_2.4G"))
    }

    private suspend fun connectSimulatedCoaster() {
        delay(20L)
        val device = BleDevice(
            id = "SIM-AA:BB:CC:00:01",
            name = "SmartCoaster-A1",
            rssi = -54,
            isSimulated = true
        )
        val result = bleManager.connect(device)
        assertTrue("Expected connect to succeed, got $result", result is AppResult.Success)
    }
}
