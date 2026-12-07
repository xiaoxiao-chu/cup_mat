package com.smartwatercoaster.app.transfer

import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.common.DispatchersProvider
import com.smartwatercoaster.app.core.model.BleDevice
import com.smartwatercoaster.app.core.model.ResourceType
import com.smartwatercoaster.app.core.model.SlotStatus
import com.smartwatercoaster.app.core.model.UploadState
import com.smartwatercoaster.app.core.model.UploadTaskRequest
import com.smartwatercoaster.app.data.ble.BleProtocolCodec
import com.smartwatercoaster.app.data.ble.BleProtocolConfig
import com.smartwatercoaster.app.data.ble.DefaultBleManager
import com.smartwatercoaster.app.data.ble.FakeBleClient
import com.smartwatercoaster.app.data.ble.FakeBleFaultConfig
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.util.Collections

class UploadManagerTest {

    private lateinit var testScope: CoroutineScope
    private lateinit var fakeClient: FakeBleClient
    private lateinit var bleManager: DefaultBleManager
    private lateinit var uploadManager: DefaultUploadManager

    private val dispatchers = object : DispatchersProvider {
        override val main: CoroutineDispatcher = Dispatchers.Default
        override val io: CoroutineDispatcher = Dispatchers.IO
        override val default: CoroutineDispatcher = Dispatchers.Default
    }

    @Before
    fun setUp() {
        createStack(ioDelayMs = 10L)
    }

    @After
    fun tearDown() {
        runBlocking {
            bleManager.disconnect()
        }
        testScope.cancel()
    }

    private fun createStack(
        ioDelayMs: Long = 10L,
        chunkAckTimeoutMs: Long = 200L,
        maxChunkRetries: Int = 3,
        faultConfig: FakeBleFaultConfig = FakeBleFaultConfig()
    ) {
        if (this::testScope.isInitialized) {
            testScope.cancel()
        }
        testScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
        val protocolConfig = BleProtocolConfig(
            defaultChunkSize = 180,
            commandTimeoutMs = 2_000L,
            chunkAckTimeoutMs = chunkAckTimeoutMs,
            maxChunkRetries = maxChunkRetries
        )
        fakeClient = FakeBleClient(
            config = protocolConfig,
            ioDelayMs = ioDelayMs,
            faultConfig = faultConfig,
            scope = testScope
        )
        bleManager = DefaultBleManager(
            realClient = fakeClient,
            fakeClient = fakeClient,
            protocolConfig = protocolConfig,
            initialSimulatedMode = true,
            scope = testScope
        )
        uploadManager = DefaultUploadManager(
            bleManager = bleManager,
            dispatchers = dispatchers,
            scope = testScope
        )
    }

    @Test
    fun endToEndUpload_reachesVerifyCommitSuccess_andUpdatesSlotAndStorage() = runBlocking {
        connectSimulatedCoaster()

        val freeBefore = (bleManager.refreshDeviceInfo() as AppResult.Success).data.storageFreeBytes
        val payload = ByteArray(600) { i -> ((i * 31) and 0xFF).toByte() }
        val crc32 = BleProtocolCodec.computeCrc32(payload)
        val request = UploadTaskRequest(
            resourceType = ResourceType.AUDIO,
            slotIndex = 3, // Initially EMPTY in FakeBleClient
            payloadBytes = payload,
            crc32 = crc32,
            displayName = "自定义提示音 4",
            durationMs = 1_500L
        )

        val observedStates = Collections.synchronizedList(mutableListOf<UploadState>())
        val collectorJob = launch(Dispatchers.Default) {
            uploadManager.uploadProgress.collect { progress ->
                if (observedStates.lastOrNull() != progress.state) {
                    observedStates.add(progress.state)
                }
            }
        }
        delay(10L)

        val result = uploadManager.startUpload(request)
        collectorJob.cancel()

        assertTrue("Expected upload success, got $result", result is AppResult.Success)
        val finalProgress = uploadManager.uploadProgress.value
        assertEquals(UploadState.SUCCESS, finalProgress.state)
        assertEquals(payload.size, finalProgress.bytesSent)
        assertEquals(payload.size, finalProgress.totalBytes)
        assertEquals(finalProgress.totalChunks, finalProgress.currentChunk)

        val verifyIdx = observedStates.indexOf(UploadState.VERIFYING)
        val commitIdx = observedStates.indexOf(UploadState.COMMITTING)
        val successIdx = observedStates.indexOf(UploadState.SUCCESS)
        assertTrue("Observed states should include VERIFYING: $observedStates", verifyIdx >= 0)
        assertTrue("Observed states should include COMMITTING after VERIFYING: $observedStates", commitIdx > verifyIdx)
        assertTrue("Observed states should include SUCCESS after COMMITTING: $observedStates", successIdx > commitIdx)

        val slotsResult = bleManager.queryAudioSlots() as AppResult.Success
        val updatedSlot = slotsResult.data.first { it.slotIndex == 3 }
        assertEquals(SlotStatus.OCCUPIED, updatedSlot.status)
        assertEquals(payload.size.toLong(), updatedSlot.sizeBytes)
        assertEquals(crc32, updatedSlot.checksumCrc32)

        val freeAfter = (bleManager.refreshDeviceInfo() as AppResult.Success).data.storageFreeBytes
        assertEquals(freeBefore - payload.size.toLong(), freeAfter)
    }

    @Test
    fun concurrentStartUpload_isRejectedWithTransferBusy() = runBlocking {
        createStack(ioDelayMs = 25L)
        connectSimulatedCoaster()

        val payload = ByteArray(1_000) { it.toByte() }
        val request = UploadTaskRequest(
            resourceType = ResourceType.AUDIO,
            slotIndex = 4,
            payloadBytes = payload,
            crc32 = BleProtocolCodec.computeCrc32(payload),
            displayName = "提示音 5",
            durationMs = 1_000L
        )

        val firstUpload = async { uploadManager.startUpload(request) }
        withTimeout(2_000L) {
            uploadManager.uploadProgress.first { it.isActive }
        }

        val secondResult = uploadManager.startUpload(request)
        assertTrue(secondResult is AppResult.Error)
        assertTrue((secondResult as AppResult.Error).error is AppError.TransferBusy)

        val firstResult = firstUpload.await()
        assertTrue(firstResult is AppResult.Success)
    }

    @Test
    fun transientChunkTimeout_retriesChunkAndStillSucceeds() = runBlocking {
        createStack(
            ioDelayMs = 10L,
            chunkAckTimeoutMs = 120L,
            maxChunkRetries = 3,
            faultConfig = FakeBleFaultConfig(timeoutOnceOnChunkSequence = 1)
        )
        connectSimulatedCoaster()

        val payload = ByteArray(500) { (it * 7).toByte() }
        val request = UploadTaskRequest(
            resourceType = ResourceType.AUDIO,
            slotIndex = 5,
            payloadBytes = payload,
            crc32 = BleProtocolCodec.computeCrc32(payload),
            displayName = "重试测试音频",
            durationMs = 1_200L
        )

        val result = uploadManager.startUpload(request)
        assertTrue("Upload should recover after single chunk timeout, got $result", result is AppResult.Success)
        assertEquals(UploadState.SUCCESS, uploadManager.uploadProgress.value.state)
        assertTrue(
            "Expected retryCount >= 1, actual=${uploadManager.uploadProgress.value.retryCount}",
            uploadManager.uploadProgress.value.retryCount >= 1
        )
    }

    @Test
    fun verifyFailureGate_transitionsToFailedAndNeverSuccess() = runBlocking {
        createStack(
            ioDelayMs = 10L,
            faultConfig = FakeBleFaultConfig(failVerifyCrc = true)
        )
        connectSimulatedCoaster()

        val payload = ByteArray(400) { it.toByte() }
        val request = UploadTaskRequest(
            resourceType = ResourceType.AUDIO,
            slotIndex = 6,
            payloadBytes = payload,
            crc32 = BleProtocolCodec.computeCrc32(payload),
            displayName = "校验失败音频",
            durationMs = 1_000L
        )

        val observedStates = Collections.synchronizedList(mutableListOf<UploadState>())
        val collectorJob = launch(Dispatchers.Default) {
            uploadManager.uploadProgress.collect { progress ->
                observedStates.add(progress.state)
            }
        }
        delay(10L)

        val result = uploadManager.startUpload(request)
        collectorJob.cancel()

        assertTrue(result is AppResult.Error)
        assertTrue((result as AppResult.Error).error is AppError.VerificationFailed)
        assertEquals(UploadState.FAILED, uploadManager.uploadProgress.value.state)
        assertFalse("Upload must NEVER reach SUCCESS when verify fails", observedStates.contains(UploadState.SUCCESS))
    }

    @Test
    fun insufficientStorage_failsWithInsufficientStorageOrDeviceRejected() = runBlocking {
        createStack(
            ioDelayMs = 10L,
            faultConfig = FakeBleFaultConfig(failInsufficientStorage = true)
        )
        connectSimulatedCoaster()

        val payload = ByteArray(400) { it.toByte() }
        val request = UploadTaskRequest(
            resourceType = ResourceType.AUDIO,
            slotIndex = 7,
            payloadBytes = payload,
            crc32 = BleProtocolCodec.computeCrc32(payload),
            displayName = "空间不足音频",
            durationMs = 1_000L
        )

        val result = uploadManager.startUpload(request)
        assertTrue(result is AppResult.Error)
        val error = (result as AppResult.Error).error
        assertTrue(
            "Expected InsufficientStorage or DeviceRejected, got $error",
            error is AppError.InsufficientStorage || error is AppError.DeviceRejected
        )
        assertEquals(UploadState.FAILED, uploadManager.uploadProgress.value.state)
    }

    @Test
    fun cancelUpload_midTransfer_transitionsCleanlyToCancelled() = runBlocking {
        createStack(ioDelayMs = 30L)
        connectSimulatedCoaster()

        val payload = ByteArray(1_800) { it.toByte() }
        val request = UploadTaskRequest(
            resourceType = ResourceType.AUDIO,
            slotIndex = 8,
            payloadBytes = payload,
            crc32 = BleProtocolCodec.computeCrc32(payload),
            displayName = "取消测试音频",
            durationMs = 2_000L
        )

        val uploadDeferred = async { uploadManager.startUpload(request) }
        withTimeout(2_000L) {
            uploadManager.uploadProgress.first { it.state == UploadState.TRANSFERRING }
        }

        uploadManager.cancelUpload()

        val result = uploadDeferred.await()
        assertTrue(result is AppResult.Error)
        assertTrue((result as AppResult.Error).error is AppError.Cancelled)
        assertEquals(UploadState.CANCELLED, uploadManager.uploadProgress.value.state)
    }

    @Test
    fun midTransferDisconnect_failsCleanlyWithBleDisconnected() = runBlocking {
        createStack(
            ioDelayMs = 10L,
            faultConfig = FakeBleFaultConfig(disconnectOnChunkSequence = 1)
        )
        connectSimulatedCoaster()

        val payload = ByteArray(600) { it.toByte() }
        val request = UploadTaskRequest(
            resourceType = ResourceType.AUDIO,
            slotIndex = 9,
            payloadBytes = payload,
            crc32 = BleProtocolCodec.computeCrc32(payload),
            displayName = "断连测试音频",
            durationMs = 1_500L
        )

        val result = uploadManager.startUpload(request)
        assertTrue(result is AppResult.Error)
        assertTrue(
            "Expected BleDisconnected, got ${(result as AppResult.Error).error}",
            result.error is AppError.BleDisconnected
        )
        assertEquals(UploadState.FAILED, uploadManager.uploadProgress.value.state)
    }

    private suspend fun connectSimulatedCoaster() {
        delay(20L)
        val device = BleDevice(
            id = "SIM-AA:BB:CC:00:01",
            name = "SmartCoaster-A1",
            rssi = -54,
            isSimulated = true
        )
        val res = bleManager.connect(device)
        assertTrue("Expected connect to succeed, got $res", res is AppResult.Success)
    }
}
