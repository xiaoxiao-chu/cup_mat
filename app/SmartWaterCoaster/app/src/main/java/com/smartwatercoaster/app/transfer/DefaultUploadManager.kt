package com.smartwatercoaster.app.transfer

import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.common.DispatchersProvider
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.DeviceInfo
import com.smartwatercoaster.app.core.model.UploadProgress
import com.smartwatercoaster.app.core.model.UploadState
import com.smartwatercoaster.app.core.model.UploadTaskRequest
import com.smartwatercoaster.app.data.ble.BleManager
import com.smartwatercoaster.app.data.ble.UploadChunkParams
import com.smartwatercoaster.app.data.ble.UploadStartParams
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.util.UUID
import java.util.concurrent.atomic.AtomicBoolean

class DefaultUploadManager(
    private val bleManager: BleManager,
    private val dispatchers: DispatchersProvider,
    private val scope: CoroutineScope
) : UploadManager {

    private val _uploadProgress = MutableStateFlow(UploadProgress())
    override val uploadProgress: StateFlow<UploadProgress> = _uploadProgress.asStateFlow()

    private val isUploading = AtomicBoolean(false)
    private val cancelRequested = AtomicBoolean(false)
    private val cancelSent = AtomicBoolean(false)
    private val disconnectedDuringTransfer = AtomicBoolean(false)
    private val cancelMutex = Mutex()

    @Volatile
    private var activeTaskId: String? = null

    @Volatile
    private var activeTransferJob: Job? = null

    override suspend fun startUpload(request: UploadTaskRequest): AppResult<Unit> {
        if (!isUploading.compareAndSet(false, true)) {
            return AppResult.Error(AppError.TransferBusy())
        }

        cancelRequested.set(false)
        cancelSent.set(false)
        disconnectedDuringTransfer.set(false)

        val taskId = generateTaskId()
        activeTaskId = taskId

        var monitorJob: Job? = null

        return try {
            // 1. PREPARING: validate connection, non-empty payload, and storage capacity
            _uploadProgress.value = UploadProgress(
                taskId = taskId,
                resourceType = request.resourceType,
                slotIndex = request.slotIndex,
                displayName = request.displayName,
                state = UploadState.PREPARING,
                bytesSent = 0,
                totalBytes = request.totalBytes,
                currentChunk = 0,
                totalChunks = 0,
                retryCount = 0,
                statusMessage = "正在准备上传资源...",
                error = null
            )

            if (!isConnected()) {
                return failUpload(AppError.BleDisconnected())
            }

            if (request.payloadBytes.isEmpty()) {
                return failUpload(AppError.ValidationError("上传资源数据为空"))
            }

            val deviceInfo = currentDeviceInfo()
            if (deviceInfo != null && request.totalBytes.toLong() > deviceInfo.storageFreeBytes) {
                return failUpload(
                    AppError.InsufficientStorage(
                        requiredBytes = request.totalBytes.toLong(),
                        availableBytes = deviceInfo.storageFreeBytes
                    )
                )
            }

            if (cancelRequested.get()) {
                return ensureCancelled(taskId)
            }

            // Observe BLE connection state throughout the active transfer
            monitorJob = scope.launch(dispatchers.default) {
                bleManager.connectionState.collect { state ->
                    if (state !is ConnectionState.Connected) {
                        disconnectedDuringTransfer.set(true)
                        activeTransferJob?.cancel(BleDisconnectedAbortException())
                    }
                }
            }

            withContext(dispatchers.io) {
                var result: AppResult<Unit> = AppResult.Error(AppError.Unknown())
                val job = launch {
                    result = runTransferPipeline(taskId, request, deviceInfo)
                }
                activeTransferJob = job
                job.join()

                when {
                    _uploadProgress.value.state == UploadState.SUCCESS -> AppResult.Success(Unit)
                    cancelRequested.get() -> ensureCancelled(taskId)
                    disconnectedDuringTransfer.get() -> {
                        if (_uploadProgress.value.state != UploadState.FAILED) {
                            failUpload(AppError.BleDisconnected())
                        } else {
                            AppResult.Error(_uploadProgress.value.error ?: AppError.BleDisconnected())
                        }
                    }
                    else -> result
                }
            }
        } catch (e: CancellationException) {
            when {
                _uploadProgress.value.state == UploadState.SUCCESS -> AppResult.Success(Unit)
                cancelRequested.get() -> ensureCancelled(taskId)
                disconnectedDuringTransfer.get() -> {
                    if (_uploadProgress.value.state != UploadState.FAILED) {
                        failUpload(AppError.BleDisconnected())
                    } else {
                        AppResult.Error(_uploadProgress.value.error ?: AppError.BleDisconnected())
                    }
                }
                else -> {
                    if (_uploadProgress.value.isActive) {
                        _uploadProgress.update {
                            it.copy(
                                state = UploadState.CANCELLED,
                                statusMessage = "传输已取消",
                                error = AppError.Cancelled()
                            )
                        }
                    }
                    throw e
                }
            }
        } finally {
            monitorJob?.cancel()
            activeTransferJob = null
            activeTaskId = null
            isUploading.set(false)
        }
    }

    private suspend fun runTransferPipeline(
        taskId: String,
        request: UploadTaskRequest,
        deviceInfo: DeviceInfo?
    ): AppResult<Unit> {
        // 2. READY: compute initial chunk size and total chunk count
        val requestedChunkSize = computeInitialChunkSize(deviceInfo)
        val initialTotalChunks = calculateTotalChunks(request.totalBytes, requestedChunkSize)

        _uploadProgress.update {
            it.copy(
                state = UploadState.READY,
                totalChunks = initialTotalChunks,
                statusMessage = "资源准备就绪"
            )
        }

        checkPreconditions(taskId)?.let { return it }

        // 3. REQUESTING: negotiate upload session and chunk size with device
        _uploadProgress.update {
            it.copy(
                state = UploadState.REQUESTING,
                statusMessage = "正在请求设备开始传输..."
            )
        }

        val startResult = bleManager.sendUploadRequest(
            UploadStartParams(
                taskId = taskId,
                resourceType = request.resourceType,
                slotIndex = request.slotIndex,
                totalBytes = request.totalBytes,
                crc32 = request.crc32,
                chunkSize = requestedChunkSize,
                durationMs = request.durationMs
            )
        )

        checkPreconditions(taskId)?.let { return it }

        val negotiatedChunkSize = when (startResult) {
            is AppResult.Success -> startResult.data.coerceAtLeast(MIN_CHUNK_SIZE)
            is AppResult.Error -> return failUpload(startResult.error)
        }

        val totalChunks = calculateTotalChunks(request.totalBytes, negotiatedChunkSize)

        // 4. TRANSFERRING: send chunks sequentially (stop-and-wait ACK)
        _uploadProgress.update {
            it.copy(
                state = UploadState.TRANSFERRING,
                bytesSent = 0,
                currentChunk = 0,
                totalChunks = totalChunks,
                retryCount = 0,
                statusMessage = "正在传输数据 (0/$totalChunks)..."
            )
        }

        val maxChunkRetries = bleManager.protocolConfig.maxChunkRetries.coerceAtLeast(0)
        var totalRetries = 0

        for (sequence in 0 until totalChunks) {
            checkPreconditions(taskId)?.let { return it }

            val offset = sequence * negotiatedChunkSize
            val end = (offset + negotiatedChunkSize).coerceAtMost(request.totalBytes)
            val slice = request.payloadBytes.copyOfRange(offset, end)
            val chunkParams = UploadChunkParams(
                taskId = taskId,
                sequence = sequence,
                offset = offset,
                data = slice
            )

            var attempt = 0
            var chunkAcked = false

            while (!chunkAcked) {
                checkPreconditions(taskId)?.let { return it }

                when (val chunkResult = bleManager.sendUploadChunk(chunkParams)) {
                    is AppResult.Success -> {
                        checkPreconditions(taskId)?.let { return it }
                        chunkAcked = true
                    }
                    is AppResult.Error -> {
                        checkPreconditions(taskId)?.let { return it }
                        val error = chunkResult.error
                        if (isTransientChunkError(error) && attempt < maxChunkRetries) {
                            attempt++
                            totalRetries++
                            _uploadProgress.update {
                                it.copy(
                                    retryCount = totalRetries,
                                    statusMessage = "分片 ${sequence + 1}/$totalChunks 重试中 ($attempt/$maxChunkRetries)..."
                                )
                            }
                        } else {
                            return failUpload(error)
                        }
                    }
                }
            }

            val sentChunks = sequence + 1
            _uploadProgress.update {
                it.copy(
                    bytesSent = end,
                    currentChunk = sentChunks,
                    statusMessage = "正在传输数据 ($sentChunks/$totalChunks)..."
                )
            }
        }

        // 5. VERIFYING: request CRC32 verification from device (MUST NOT report SUCCESS here)
        checkPreconditions(taskId)?.let { return it }

        _uploadProgress.update {
            it.copy(
                state = UploadState.VERIFYING,
                statusMessage = "正在校验资源完整性..."
            )
        }

        val verifyResult = bleManager.sendUploadVerify(taskId, request.crc32)
        checkPreconditions(taskId)?.let { return it }
        if (verifyResult is AppResult.Error) {
            return failUpload(verifyResult.error)
        }

        // 6. COMMITTING: commit verified resource on device
        checkPreconditions(taskId)?.let { return it }

        _uploadProgress.update {
            it.copy(
                state = UploadState.COMMITTING,
                statusMessage = "正在写入并切换资源..."
            )
        }

        val commitResult = bleManager.sendUploadCommit(taskId)
        checkPreconditions(taskId)?.let { return it }
        if (commitResult is AppResult.Error) {
            return failUpload(commitResult.error)
        }

        // 7. SUCCESS: ONLY after both verify and commit ACKs succeed
        _uploadProgress.update {
            it.copy(
                state = UploadState.SUCCESS,
                bytesSent = request.totalBytes,
                currentChunk = totalChunks,
                statusMessage = "上传并切换成功",
                error = null
            )
        }
        return AppResult.Success(Unit)
    }

    override suspend fun cancelUpload() {
        if (!_uploadProgress.value.isActive) {
            return
        }

        cancelRequested.set(true)
        val taskId = activeTaskId

        _uploadProgress.update { current ->
            if (current.isActive && current.state != UploadState.CANCELLING) {
                current.copy(
                    state = UploadState.CANCELLING,
                    statusMessage = "正在取消传输..."
                )
            } else {
                current
            }
        }

        if (!_uploadProgress.value.isActive) {
            return
        }

        activeTransferJob?.cancel(UserCancelAbortException())

        if (taskId != null) {
            ensureCancelled(taskId)
        } else {
            _uploadProgress.update { current ->
                if (current.isActive) {
                    current.copy(
                        state = UploadState.CANCELLED,
                        statusMessage = "传输已取消",
                        error = AppError.Cancelled()
                    )
                } else {
                    current
                }
            }
        }
    }

    override fun resetState() {
        if (!_uploadProgress.value.isActive) {
            _uploadProgress.value = UploadProgress()
        }
    }

    private suspend fun checkPreconditions(taskId: String): AppResult.Error? {
        if (cancelRequested.get()) {
            return ensureCancelled(taskId)
        }
        if (disconnectedDuringTransfer.get() || !isConnected()) {
            return failUpload(AppError.BleDisconnected())
        }
        return null
    }

    private suspend fun ensureCancelled(taskId: String): AppResult.Error {
        return cancelMutex.withLock {
            if (!_uploadProgress.value.isActive) {
                return@withLock AppResult.Error(_uploadProgress.value.error ?: AppError.Cancelled())
            }

            _uploadProgress.update { current ->
                if (current.isActive && current.state != UploadState.CANCELLING) {
                    current.copy(
                        state = UploadState.CANCELLING,
                        statusMessage = "正在取消传输..."
                    )
                } else {
                    current
                }
            }

            if (!_uploadProgress.value.isActive) {
                return@withLock AppResult.Error(_uploadProgress.value.error ?: AppError.Cancelled())
            }

            if (cancelSent.compareAndSet(false, true)) {
                withContext(dispatchers.io) {
                    runCatching { bleManager.sendUploadCancel(taskId) }
                }
            }

            val cancelledError = AppError.Cancelled()
            _uploadProgress.update { current ->
                if (current.isActive) {
                    current.copy(
                        state = UploadState.CANCELLED,
                        statusMessage = "传输已取消",
                        error = cancelledError
                    )
                } else {
                    current
                }
            }
            AppResult.Error(_uploadProgress.value.error ?: cancelledError)
        }
    }

    private fun failUpload(error: AppError): AppResult.Error {
        _uploadProgress.update {
            it.copy(
                state = UploadState.FAILED,
                statusMessage = error.message,
                error = error
            )
        }
        return AppResult.Error(error)
    }

    private fun isConnected(): Boolean =
        bleManager.connectionState.value is ConnectionState.Connected

    private fun currentDeviceInfo(): DeviceInfo? =
        bleManager.currentDeviceInfo.value
            ?: (bleManager.connectionState.value as? ConnectionState.Connected)?.deviceInfo

    private fun computeInitialChunkSize(deviceInfo: DeviceInfo?): Int {
        val protocolDefault = bleManager.protocolConfig.defaultChunkSize
        val deviceMax = deviceInfo?.capabilities?.maxChunkBytes
        val base = if (deviceMax != null && deviceMax > 0) {
            minOf(protocolDefault, deviceMax)
        } else {
            protocolDefault
        }
        return base.coerceAtLeast(MIN_CHUNK_SIZE)
    }

    private fun calculateTotalChunks(totalBytes: Int, chunkSize: Int): Int {
        if (totalBytes <= 0) return 0
        return (totalBytes + chunkSize - 1) / chunkSize
    }

    private fun isTransientChunkError(error: AppError): Boolean =
        error is AppError.BleTimeout || error is AppError.ProtocolError

    private fun generateTaskId(): String =
        "up_${UUID.randomUUID().toString().replace("-", "").take(8)}"

    private class BleDisconnectedAbortException :
        CancellationException("BLE disconnected during upload")

    private class UserCancelAbortException :
        CancellationException("Upload cancelled by user")

    companion object {
        private const val MIN_CHUNK_SIZE = 16
    }
}
