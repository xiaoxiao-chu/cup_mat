package com.smartwatercoaster.app.data.ble

import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.AudioSlotInfo
import com.smartwatercoaster.app.core.model.BleDevice
import com.smartwatercoaster.app.core.model.ConnectionState
import com.smartwatercoaster.app.core.model.DeviceInfo
import com.smartwatercoaster.app.core.model.ImageSlotInfo
import com.smartwatercoaster.app.core.model.ReminderConfig
import com.smartwatercoaster.app.core.model.ResourceType
import com.smartwatercoaster.app.core.model.WifiProvisionRequest
import com.smartwatercoaster.app.core.model.WifiProvisionState
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.withContext
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.channelFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicInteger

/**
 * BLE 管理器默认实现。
 * 负责真实/模拟客户端切换、请求/响应 reqId 关联、超时控制、连接状态维护与全部协议指令封装。
 *
 * 安全约束：严禁打印或记录 Wi-Fi 明文密码。
 */
class DefaultBleManager(
    private val realClient: BleClient,
    private val fakeClient: BleClient,
    override val protocolConfig: BleProtocolConfig = BleProtocolConfig(),
    initialSimulatedMode: Boolean = true,
    private val scope: CoroutineScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
) : BleManager {

    private val _isSimulatedMode = MutableStateFlow(initialSimulatedMode)
    override val isSimulatedMode: StateFlow<Boolean> = _isSimulatedMode.asStateFlow()

    private val _scannedDevices = MutableStateFlow<List<BleDevice>>(emptyList())
    override val scannedDevices: StateFlow<List<BleDevice>> = _scannedDevices.asStateFlow()

    private val _isScanning = MutableStateFlow(false)
    override val isScanning: StateFlow<Boolean> = _isScanning.asStateFlow()

    private val _connectionState = MutableStateFlow<ConnectionState>(ConnectionState.Disconnected)
    override val connectionState: StateFlow<ConnectionState> = _connectionState.asStateFlow()

    private val _currentDeviceInfo = MutableStateFlow<DeviceInfo?>(null)
    override val currentDeviceInfo: StateFlow<DeviceInfo?> = _currentDeviceInfo.asStateFlow()

    private val _incomingEvents = MutableSharedFlow<BleProtocolCodec.DecodedFrame>(extraBufferCapacity = 32)

    private val reqIdGenerator = AtomicInteger(1)
    private val pendingRequests = ConcurrentHashMap<Int, CompletableDeferred<BleProtocolCodec.DecodedFrame>>()
    private val modeMutex = Mutex()
    private val reassemblyLock = Any()
    private val reassemblyBuffer = ByteArrayOutputStream()

    @Volatile
    private var activeClient: BleClient = if (initialSimulatedMode) fakeClient else realClient

    private var clientObserverJobs: List<Job> = emptyList()

    init {
        attachClientObserversLocked(activeClient)
    }

    private fun attachClientObserversLocked(client: BleClient) {
        clientObserverJobs.forEach { it.cancel() }
        clientObserverJobs = listOf(
            scope.launch {
                client.scannedDevices.collect { devices ->
                    _scannedDevices.value = devices
                }
            },
            scope.launch {
                client.isScanning.collect { scanning ->
                    _isScanning.value = scanning
                }
            },
            scope.launch {
                client.connectionEvents.collect { event ->
                    handleLowLevelConnectionEvent(event)
                }
            },
            scope.launch {
                client.incomingNotifications.collect { rawBytes ->
                    handleIncomingNotification(rawBytes)
                }
            }
        )
    }

    private fun clearReassemblyBuffer() {
        synchronized(reassemblyLock) {
            reassemblyBuffer.reset()
        }
    }

    private fun handleLowLevelConnectionEvent(event: LowLevelConnectionEvent) {
        when (event) {
            LowLevelConnectionEvent.Disconnected -> {
                clearReassemblyBuffer()
                failAllPendingRequests()
                _currentDeviceInfo.value = null
                if (_connectionState.value !is ConnectionState.ConnectionFailed) {
                    _connectionState.value = ConnectionState.Disconnected
                }
            }

            is LowLevelConnectionEvent.Connecting -> {
                clearReassemblyBuffer()
                _connectionState.value = ConnectionState.Connecting(event.device)
            }

            is LowLevelConnectionEvent.Connected -> {
                // 等待 connect() 完成 refreshDeviceInfo() 后切换至 ConnectionState.Connected
            }

            is LowLevelConnectionEvent.UnexpectedDisconnect -> {
                clearReassemblyBuffer()
                failAllPendingRequests()
                _currentDeviceInfo.value = null
                _connectionState.value = ConnectionState.ConnectionLost(event.device, event.reason)
            }

            is LowLevelConnectionEvent.ConnectError -> {
                clearReassemblyBuffer()
                failAllPendingRequests()
                _currentDeviceInfo.value = null
                _connectionState.value = ConnectionState.ConnectionFailed(event.device, event.reason)
            }
        }
    }

    private fun handleIncomingNotification(rawBytes: ByteArray) {
        if (rawBytes.isEmpty()) return
        val decodedFrames = extractCompleteFrames(rawBytes)
        for (frame in decodedFrames) {
            when (frame.msgType) {
                BleProtocolCodec.MSG_CMD_RESP,
                BleProtocolCodec.MSG_DATA_ACK -> {
                    pendingRequests.remove(frame.reqId)?.complete(frame)
                }

                BleProtocolCodec.MSG_EVENT -> {
                    _incomingEvents.tryEmit(frame)
                }
            }
        }
    }

    private fun extractCompleteFrames(rawBytes: ByteArray): List<BleProtocolCodec.DecodedFrame> {
        val frames = mutableListOf<BleProtocolCodec.DecodedFrame>()
        synchronized(reassemblyLock) {
            if (reassemblyBuffer.size() + rawBytes.size > MAX_REASSEMBLY_BUFFER_BYTES) {
                reassemblyBuffer.reset()
            }
            reassemblyBuffer.write(rawBytes)
            val buf = reassemblyBuffer.toByteArray()
            var cursor = 0

            while (cursor < buf.size) {
                val remaining = buf.size - cursor
                if (remaining < 2) {
                    if (buf[cursor] != BleProtocolCodec.MAGIC_0) {
                        cursor = buf.size
                    }
                    break
                }
                if (buf[cursor] != BleProtocolCodec.MAGIC_0 || buf[cursor + 1] != BleProtocolCodec.MAGIC_1) {
                    cursor++
                    continue
                }
                if (remaining < FRAME_HEADER_SIZE) {
                    break
                }
                val payloadLen = ((buf[cursor + 6].toInt() and 0xFF) shl 8) or
                    (buf[cursor + 7].toInt() and 0xFF)
                if (payloadLen > 2048) { cursor += 2; continue }
                val frameTotalLen = FRAME_HEADER_SIZE + payloadLen + FRAME_CRC16_SIZE
                if (remaining < frameTotalLen) {
                    break
                }

                val candidate = buf.copyOfRange(cursor, cursor + frameTotalLen)
                val decoded = BleProtocolCodec.decodeFrame(candidate)
                if (decoded != null) {
                    frames.add(decoded)
                    cursor += frameTotalLen
                } else {
                    // 帧头误匹配或 CRC 校验失败，跳过当前 2 字节魔数继续重同步
                    cursor += 2
                }
            }

            reassemblyBuffer.reset()
            if (cursor < buf.size) {
                reassemblyBuffer.write(buf, cursor, buf.size - cursor)
            }
        }
        return frames
    }

    private fun failAllPendingRequests() {
        val keys = pendingRequests.keys.toList()
        keys.forEach { key ->
            pendingRequests.remove(key)?.cancel()
        }
    }

    private fun nextReqId(): Int {
        val next = reqIdGenerator.getAndIncrement()
        val masked = next and 0xFFFF
        return if (masked == 0) nextReqId() else masked
    }

    override suspend fun setSimulatedMode(enabled: Boolean) = modeMutex.withLock {
        if (_isSimulatedMode.value == enabled) return@withLock
        disconnect()
        clearReassemblyBuffer()
        _scannedDevices.value = emptyList()
        _isScanning.value = false
        _isSimulatedMode.value = enabled
        activeClient = if (enabled) fakeClient else realClient
        attachClientObserversLocked(activeClient)
    }

    override suspend fun startScan(): AppResult<Unit> {
        return activeClient.startScan()
    }

    override suspend fun stopScan() {
        activeClient.stopScan()
    }

    override suspend fun connect(device: BleDevice): AppResult<DeviceInfo> {
        _connectionState.value = ConnectionState.Connecting(device)
        when (val connectResult = activeClient.connect(device)) {
            is AppResult.Error -> {
                _currentDeviceInfo.value = null
                _connectionState.value = ConnectionState.ConnectionFailed(device, connectResult.error.message)
                return connectResult
            }

            is AppResult.Success -> Unit
        }

        return when (val infoResult = refreshDeviceInfo()) {
            is AppResult.Success -> {
                _currentDeviceInfo.value = infoResult.data
                _connectionState.value = ConnectionState.Connected(device, infoResult.data)
                infoResult
            }

            is AppResult.Error -> {
                activeClient.disconnect()
                _currentDeviceInfo.value = null
                _connectionState.value = ConnectionState.ConnectionFailed(device, infoResult.error.message)
                infoResult
            }
        }
    }

    override suspend fun disconnect() {
        clearReassemblyBuffer()
        failAllPendingRequests()
        activeClient.stopScan()
        activeClient.disconnect()
        _currentDeviceInfo.value = null
        _connectionState.value = ConnectionState.Disconnected
    }

    override suspend fun refreshDeviceInfo(): AppResult<DeviceInfo> {
        val reqJson = BleProtocolCodec.buildGetDeviceInfoRequest()
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> {
                val data = resp.data.data
                    ?: return AppResult.Error(AppError.ProtocolError("设备信息响应缺少 data 字段"))
                val info = BleProtocolCodec.parseDeviceInfo(data)
                _currentDeviceInfo.value = info
                val currentConn = _connectionState.value
                if (currentConn is ConnectionState.Connected) {
                    _connectionState.value = ConnectionState.Connected(currentConn.device, info)
                }
                AppResult.Success(info)
            }
        }
    }

    override suspend fun readReminderConfig(): AppResult<ReminderConfig> {
        val reqJson = BleProtocolCodec.buildGetReminderRequest()
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> {
                val data = resp.data.data
                    ?: return AppResult.Error(AppError.ProtocolError("提醒设置响应缺少 data 字段"))
                AppResult.Success(BleProtocolCodec.parseReminderConfig(data))
            }
        }
    }

    override suspend fun writeReminderConfig(config: ReminderConfig): AppResult<ReminderConfig> {
        val reqJson = BleProtocolCodec.buildSetReminderRequest(config)
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> {
                val data = resp.data.data
                val saved = if (data != null) BleProtocolCodec.parseReminderConfig(data) else config
                AppResult.Success(saved)
            }
        }
    }

    override fun provisionWifi(request: WifiProvisionRequest): Flow<WifiProvisionState> = channelFlow {
        if (!isLowLevelConnected()) {
            send(WifiProvisionState.Failed("设备未连接，请先连接水杯垫"))
            return@channelFlow
        }

        send(WifiProvisionState.Sending)

        // 先订阅事件通道，防止发送命令后快速返回的 Notify 事件丢失
        val eventChannel = Channel<WifiProvisionState>(Channel.BUFFERED)
        var provisionFinished = false
        val collectorJob = launch(start = CoroutineStart.UNDISPATCHED) {
            _incomingEvents.collect { frame ->
                val json = try {
                    JSONObject(frame.payloadAsUtf8())
                } catch (_: Exception) {
                    null
                } ?: return@collect
                val state = BleProtocolCodec.parseWifiEvent(json) ?: return@collect
                eventChannel.trySend(state)
            }
        }
        val disconnectWatcherJob = launch {
            connectionState.collect { connState ->
                if (connState is ConnectionState.Disconnected ||
                    connState is ConnectionState.ConnectionLost ||
                    connState is ConnectionState.ConnectionFailed
                ) {
                    eventChannel.trySend(WifiProvisionState.Failed("蓝牙连接已断开"))
                    eventChannel.close()
                }
            }
        }

        try {
            // 安全约束：严禁记录包含 password 的 JSON
            val reqJson = BleProtocolCodec.buildSetWifiRequest(request)
            when (val cmdResp = sendControlAndAwaitResponse(reqJson)) {
                is AppResult.Error -> {
                    send(WifiProvisionState.Failed(cmdResp.error.message))
                    return@channelFlow
                }

                is AppResult.Success -> Unit
            }

            val completed = withTimeoutOrNull(WIFI_PROVISION_TIMEOUT_MS) {
                for (state in eventChannel) {
                    send(state)
                    when (state) {
                        is WifiProvisionState.Saved -> {
                            provisionFinished = true
                            updateDeviceWifiState(connected = true, ssid = state.ssid.ifBlank { request.ssid })
                            return@withTimeoutOrNull true
                        }

                        is WifiProvisionState.Failed -> {
                            provisionFinished = true
                            return@withTimeoutOrNull true
                        }

                        else -> Unit
                    }
                }
                false
            }

            if (completed != true) {
                send(WifiProvisionState.Failed("Wi-Fi 配网超时，请检查 2.4GHz 网络和密码后重试"))
            }
        } finally {
            if (!provisionFinished && isLowLevelConnected()) withContext(NonCancellable) {
                runCatching { sendControlAndAwaitResponse(JSONObject().put("cmd", "cancel_wifi").toString()) }
            }
            disconnectWatcherJob.cancel()
            collectorJob.cancel()
            eventChannel.close()
        }
    }

    private fun updateDeviceWifiState(connected: Boolean, ssid: String?) {
        val info = _currentDeviceInfo.value ?: return
        val updated = info.copy(wifiConnected = connected, wifiSsid = ssid)
        _currentDeviceInfo.value = updated
        val currentConn = _connectionState.value
        if (currentConn is ConnectionState.Connected) {
            _connectionState.value = ConnectionState.Connected(currentConn.device, updated)
        }
    }

    override suspend fun queryImageSlots(): AppResult<List<ImageSlotInfo>> {
        val reqJson = BleProtocolCodec.buildGetSlotsRequest(ResourceType.IMAGE)
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> {
                val data = resp.data.data
                    ?: return AppResult.Error(AppError.ProtocolError("图片槽位响应缺少 data 字段"))
                AppResult.Success(BleProtocolCodec.parseImageSlots(data))
            }
        }
    }

    override suspend fun queryAudioSlots(): AppResult<List<AudioSlotInfo>> {
        val reqJson = BleProtocolCodec.buildGetSlotsRequest(ResourceType.AUDIO)
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> {
                val data = resp.data.data
                    ?: return AppResult.Error(AppError.ProtocolError("音频槽位响应缺少 data 字段"))
                AppResult.Success(BleProtocolCodec.parseAudioSlots(data))
            }
        }
    }

    override suspend fun sendUploadRequest(params: UploadStartParams): AppResult<Int> {
        val reqJson = BleProtocolCodec.buildUploadStartRequest(params)
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> {
                val negotiatedChunk = resp.data.data?.optInt("chunkSize", params.chunkSize)
                    ?: params.chunkSize
                AppResult.Success(negotiatedChunk)
            }
        }
    }

    override suspend fun sendUploadChunk(params: UploadChunkParams): AppResult<Unit> {
        if (!isLowLevelConnected()) {
            return AppResult.Error(AppError.BleDisconnected())
        }
        val reqId = nextReqId()
        val deferred = CompletableDeferred<BleProtocolCodec.DecodedFrame>()
        pendingRequests[reqId] = deferred

        val frameBytes = BleProtocolCodec.encodeDataChunkFrame(
            reqId = reqId,
            taskId = params.taskId,
            sequence = params.sequence,
            offset = params.offset,
            chunkData = params.data
        )

        when (val writeResult = activeClient.writeData(frameBytes)) {
            is AppResult.Error -> {
                pendingRequests.remove(reqId)
                return writeResult
            }

            is AppResult.Success -> Unit
        }

        val ackFrame = try {
            withTimeoutOrNull(protocolConfig.chunkAckTimeoutMs) {
                deferred.await()
            }
        } catch (e: CancellationException) {
            pendingRequests.remove(reqId)
            if (!currentCoroutineContext().isActive) {
                throw e
            }
            return AppResult.Error(AppError.BleDisconnected())
        }

        if (ackFrame == null) {
            pendingRequests.remove(reqId)
            return AppResult.Error(AppError.BleTimeout("分片 #${params.sequence} 确认超时"))
        }

        val ackResp = BleProtocolCodec.parseResponseEnvelope(ackFrame.payloadAsUtf8())
            ?: return AppResult.Error(AppError.ProtocolError("无法解析分片确认响应"))
        return if (ackResp.ok) {
            AppResult.Success(Unit)
        } else {
            AppResult.Error(mapProtocolError(ackResp))
        }
    }

    override suspend fun sendUploadVerify(taskId: String, crc32: Long): AppResult<Unit> {
        val reqJson = BleProtocolCodec.buildUploadVerifyRequest(taskId, crc32)
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> AppResult.Success(Unit)
        }
    }

    override suspend fun sendUploadCommit(taskId: String): AppResult<Unit> {
        val reqJson = BleProtocolCodec.buildUploadCommitRequest(taskId)
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> AppResult.Success(Unit)
        }
    }

    override suspend fun sendUploadCancel(taskId: String): AppResult<Unit> {
        val reqJson = BleProtocolCodec.buildUploadCancelRequest(taskId)
        return when (val resp = sendControlAndAwaitResponse(reqJson)) {
            is AppResult.Error -> resp
            is AppResult.Success -> AppResult.Success(Unit)
        }
    }

    private fun isLowLevelConnected(): Boolean {
        return activeClient.connectionEvents.value is LowLevelConnectionEvent.Connected
    }

    private suspend fun sendControlAndAwaitResponse(
        jsonPayload: String,
        timeoutMs: Long = protocolConfig.commandTimeoutMs
    ): AppResult<BleProtocolCodec.ProtocolResponse> {
        if (!isLowLevelConnected()) {
            return AppResult.Error(AppError.BleDisconnected())
        }

        val reqId = nextReqId()
        val deferred = CompletableDeferred<BleProtocolCodec.DecodedFrame>()
        pendingRequests[reqId] = deferred

        val frameBytes = BleProtocolCodec.encodeControlFrame(
            msgType = BleProtocolCodec.MSG_CMD_REQ,
            reqId = reqId,
            jsonPayload = jsonPayload
        )

        when (val writeResult = activeClient.writeControl(frameBytes)) {
            is AppResult.Error -> {
                pendingRequests.remove(reqId)
                return writeResult
            }

            is AppResult.Success -> Unit
        }

        val respFrame = try {
            withTimeoutOrNull(timeoutMs) {
                deferred.await()
            }
        } catch (e: CancellationException) {
            pendingRequests.remove(reqId)
            if (!currentCoroutineContext().isActive) {
                throw e
            }
            return AppResult.Error(AppError.BleDisconnected())
        }

        if (respFrame == null) {
            pendingRequests.remove(reqId)
            return AppResult.Error(AppError.BleTimeout())
        }

        val parsed = BleProtocolCodec.parseResponseEnvelope(respFrame.payloadAsUtf8())
            ?: return AppResult.Error(AppError.ProtocolError("无法解析设备响应 JSON"))

        return if (parsed.ok) {
            AppResult.Success(parsed)
        } else {
            AppResult.Error(mapProtocolError(parsed))
        }
    }

    private fun mapProtocolError(resp: BleProtocolCodec.ProtocolResponse): AppError {
        val msg = resp.message.ifBlank { "设备返回错误 (${resp.code})" }
        return when (resp.code) {
            BleProtocolCodec.ERR_INSUFFICIENT_STORAGE -> AppError.InsufficientStorage(
                requiredBytes = resp.data?.optLong("requiredBytes", 0L) ?: 0L,
                availableBytes = resp.data?.optLong("availableBytes", 0L) ?: 0L,
                message = msg
            )

            BleProtocolCodec.ERR_VERIFICATION_FAILED -> AppError.VerificationFailed(msg)
            BleProtocolCodec.ERR_TRANSFER_BUSY -> AppError.TransferBusy(msg)
            BleProtocolCodec.ERR_INVALID_PARAM -> AppError.ValidationError(msg)
            else -> AppError.DeviceRejected(code = resp.code, message = msg)
        }
    }

    companion object {
        private const val WIFI_PROVISION_TIMEOUT_MS = 20_000L
        private const val FRAME_HEADER_SIZE = 8
        private const val FRAME_CRC16_SIZE = 2
        private const val MAX_REASSEMBLY_BUFFER_BYTES = 64 * 1024
    }
}
