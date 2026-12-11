package com.smartwatercoaster.app.data.ble

import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.BleDevice
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.ImageSlotType
import com.smartwatercoaster.app.core.model.ReminderConfig
import com.smartwatercoaster.app.core.model.WifiProvisionRequest
import com.smartwatercoaster.app.core.model.WifiProvisionState
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class BleProtocolAndManagerTest {

    private lateinit var testScope: CoroutineScope
    private lateinit var fakeClient: FakeBleClient
    private lateinit var bleManager: DefaultBleManager

    @Before
    fun setUp() {
        testScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
        val protocolConfig = BleProtocolConfig(
            commandTimeoutMs = 2_000L,
            chunkAckTimeoutMs = 1_000L,
            maxChunkRetries = 2
        )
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
    }

    @Test
    fun controlFrame_encodeDecodeRoundtrip_preservesHeaderAndPayload() {
        val jsonPayload = BleProtocolCodec.buildGetDeviceInfoRequest()
        val encoded = BleProtocolCodec.encodeControlFrame(
            msgType = BleProtocolCodec.MSG_CMD_REQ,
            reqId = 42,
            jsonPayload = jsonPayload
        )

        val decoded = BleProtocolCodec.decodeFrame(encoded)
        assertNotNull(decoded)
        assertEquals(BleProtocolCodec.PROTOCOL_VERSION, decoded!!.version)
        assertEquals(BleProtocolCodec.MSG_CMD_REQ, decoded.msgType)
        assertEquals(42, decoded.reqId)
        assertEquals(jsonPayload, decoded.payloadAsUtf8())
    }

    @Test
    fun dataChunkFrame_encodeDecodeRoundtrip_preservesMetadataAndBinaryData() {
        val rawChunk = byteArrayOf(0x01, 0x7F, 0x00, 0xFE.toByte(), 0x55, 0xAA.toByte())
        val encoded = BleProtocolCodec.encodeDataChunkFrame(
            reqId = 108,
            taskId = "up_deadbeef",
            sequence = 3,
            offset = 540,
            chunkData = rawChunk
        )

        val decodedFrame = BleProtocolCodec.decodeFrame(encoded)
        assertNotNull(decodedFrame)
        assertEquals(BleProtocolCodec.MSG_DATA_CHUNK, decodedFrame!!.msgType)
        assertEquals(108, decodedFrame.reqId)

        val decodedChunk = BleProtocolCodec.decodeDataChunkPayload(decodedFrame.payload)
        assertNotNull(decodedChunk)
        assertEquals("up_deadbeef", decodedChunk!!.taskId)
        assertEquals(3, decodedChunk.sequence)
        assertEquals(540, decodedChunk.offset)
        assertArrayEquals(rawChunk, decodedChunk.data)
    }

    @Test
    fun decodeFrame_rejectsCorruptedCrc16AndInvalidMagic() {
        val valid = BleProtocolCodec.encodeControlFrame(
            msgType = BleProtocolCodec.MSG_CMD_REQ,
            reqId = 7,
            jsonPayload = """{"cmd":"get_reminder"}"""
        )

        // Corrupt a payload byte
        val corruptedPayload = valid.copyOf()
        corruptedPayload[10] = (corruptedPayload[10].toInt() xor 0xFF).toByte()
        assertNull(BleProtocolCodec.decodeFrame(corruptedPayload))

        // Corrupt the CRC16 footer byte
        val corruptedCrc = valid.copyOf()
        corruptedCrc[corruptedCrc.lastIndex] = (corruptedCrc[corruptedCrc.lastIndex].toInt() xor 0x01).toByte()
        assertNull(BleProtocolCodec.decodeFrame(corruptedCrc))

        // Corrupt magic header
        val corruptedMagic = valid.copyOf()
        corruptedMagic[0] = 0x00
        assertNull(BleProtocolCodec.decodeFrame(corruptedMagic))
    }

    @Test
    fun wifiProvisionRequest_toString_redactsPassword() {
        val request = WifiProvisionRequest(ssid = "Home", password = "SuperSecret123")
        val rendered = request.toString()

        assertFalse("toString must not leak plaintext password", rendered.contains("SuperSecret123"))
        assertTrue("toString should include SSID", rendered.contains("Home"))
        assertTrue("toString should mask password", rendered.contains("***"))
    }

    @Test
    fun scan_discoversSimulatedCoasters_andStopScanClearsScanningFlag() = runBlocking {
        delay(20L)
        val startResult = bleManager.startScan()
        assertTrue(startResult is AppResult.Success)

        val devices = withTimeout(2_000L) {
            bleManager.scannedDevices.first { it.size >= 2 }
        }
        assertEquals(2, devices.size)
        assertTrue(devices.all { it.isSimulated })
        assertTrue(devices.any { it.name == "SmartCoaster-A1" })
        assertTrue(devices.any { it.name == "SmartCoaster-Pro" })

        bleManager.stopScan()
        withTimeout(1_000L) {
            bleManager.isScanning.first { !it }
        }
        assertFalse(bleManager.isScanning.value)
    }

    @Test
    fun connect_readsDeviceInfo_andUpdatesConnectionState() = runBlocking {
        val device = connectFirstSimulatedDevice()
        val state = bleManager.connectionState.value
        assertTrue(state is ConnectionState.Connected)
        val connected = state as ConnectionState.Connected
        assertEquals(device.id, connected.device.id)
        assertEquals(4, connected.deviceInfo.capabilities.imageSlotCount)
        assertEquals(10, connected.deviceInfo.capabilities.audioSlotCount)
        assertTrue(connected.deviceInfo.storageTotalBytes > 0L)
        assertTrue(connected.deviceInfo.storageFreeBytes > 0L)
        assertEquals(connected.deviceInfo, bleManager.currentDeviceInfo.value)
    }

    @Test
    fun reminderConfig_readWritePersist_andRejectInvalidOrFaultInjectedValues() = runBlocking {
        connectFirstSimulatedDevice()

        val initial = bleManager.readReminderConfig()
        assertTrue(initial is AppResult.Success)
        assertEquals(45, (initial as AppResult.Success).data.intervalMinutes)

        val updatedConfig = ReminderConfig(
            intervalMinutes = 60,
            volume = 35,
            brightness = 70,
            lightMode = 4,
            nightEnabled = false,
            city = "上海"
        )
        val writeValid = bleManager.writeReminderConfig(updatedConfig)
        assertTrue(writeValid is AppResult.Success)
        assertEquals(updatedConfig, (writeValid as AppResult.Success).data)

        val persisted = bleManager.readReminderConfig()
        assertTrue(persisted is AppResult.Success)
        assertEquals(updatedConfig, (persisted as AppResult.Success).data)

        // Out-of-range value rejected
        val outOfRange = bleManager.writeReminderConfig(ReminderConfig(intervalMinutes = 2))
        assertTrue(outOfRange is AppResult.Error)
        assertTrue((outOfRange as AppResult.Error).error is AppError.ValidationError)

        // Fault injection: device rejects save
        fakeClient.faultConfig = fakeClient.faultConfig.copy(failReminderSave = true)
        val faultResult = bleManager.writeReminderConfig(updatedConfig.copy(intervalMinutes = 90))
        assertTrue(faultResult is AppResult.Error)
        assertTrue((faultResult as AppResult.Error).error is AppError.DeviceRejected)

        // Failed saves preserve every previously persisted setting.
        val afterFailure = bleManager.readReminderConfig()
        assertTrue(afterFailure is AppResult.Success)
        assertEquals(updatedConfig, (afterFailure as AppResult.Success).data)
    }

    @Test
    fun wifiProvisioning_successEmitsThreeStageFlow_andFailWifiEmitsFailed() = runBlocking {
        connectFirstSimulatedDevice()

        val successStates = withTimeout(3_000L) {
            bleManager.provisionWifi(
                WifiProvisionRequest(ssid = "Home_2.4G", password = "ValidPassword123")
            ).toList()
        }

        assertEquals(5, successStates.size)
        assertEquals(WifiProvisionState.Sending, successStates[0])
        assertEquals(WifiProvisionState.Accepted, successStates[1])
        assertEquals(WifiProvisionState.Connecting, successStates[2])
        assertTrue(successStates[3] is WifiProvisionState.Connected)
        assertEquals(WifiProvisionState.Saved("Home_2.4G"), successStates[4])
        assertEquals("Home_2.4G", bleManager.currentDeviceInfo.value?.wifiSsid)
        assertEquals(true, bleManager.currentDeviceInfo.value?.wifiConnected)

        val failureStates = withTimeout(3_000L) {
            bleManager.provisionWifi(
                WifiProvisionRequest(ssid = "FAIL_WIFI", password = "ValidPassword123")
            ).toList()
        }

        assertEquals(WifiProvisionState.Sending, failureStates.first())
        assertTrue(failureStates.contains(WifiProvisionState.Accepted))
        assertTrue(failureStates.contains(WifiProvisionState.Connecting))
        assertTrue(failureStates.last() is WifiProvisionState.Failed)
    }

    @Test
    fun querySlots_returnsFourImageSlotsAndTenAudioSlots() = runBlocking {
        connectFirstSimulatedDevice()

        val imageResult = bleManager.queryImageSlots()
        assertTrue(imageResult is AppResult.Success)
        val imageSlots = (imageResult as AppResult.Success).data
        assertEquals(4, imageSlots.size)
        assertEquals(ImageSlotType.entries, imageSlots.map { it.slotType })

        val audioResult = bleManager.queryAudioSlots()
        assertTrue(audioResult is AppResult.Success)
        val audioSlots = (audioResult as AppResult.Success).data
        assertEquals(10, audioSlots.size)
        assertEquals((0 until 10).toList(), audioSlots.map { it.slotIndex })
    }

    @Test
    fun unexpectedDisconnect_transitionsToConnectionLostAndClearsDeviceInfo() = runBlocking {
        val device = connectFirstSimulatedDevice()

        fakeClient.simulateUnexpectedDisconnect("链路意外断开")

        val lostState = withTimeout(2_000L) {
            bleManager.connectionState.first { it is ConnectionState.ConnectionLost }
        } as ConnectionState.ConnectionLost

        assertEquals(device.id, lostState.device.id)
        assertEquals("链路意外断开", lostState.reason)
        assertNull(bleManager.currentDeviceInfo.value)
    }

    private suspend fun connectFirstSimulatedDevice(): BleDevice {
        delay(20L)
        val device = BleDevice(
            id = "SIM-AA:BB:CC:00:01",
            name = "SmartCoaster-A1",
            rssi = -54,
            isSimulated = true
        )
        val result = bleManager.connect(device)
        assertTrue("Expected connect to succeed, got $result", result is AppResult.Success)
        return device
    }
}
