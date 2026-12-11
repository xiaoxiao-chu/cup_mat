package com.smartwatercoaster.app.data.ble

import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.AudioSlotInfo
import com.smartwatercoaster.app.core.model.AudioSpec
import com.smartwatercoaster.app.core.model.BleDevice
import com.smartwatercoaster.app.core.model.DeviceCapabilities
import com.smartwatercoaster.app.core.model.DeviceInfo
import com.smartwatercoaster.app.core.model.ImageSlotInfo
import com.smartwatercoaster.app.core.model.ImageSlotType
import com.smartwatercoaster.app.core.model.ImageSpec
import com.smartwatercoaster.app.core.model.ReminderConfig
import com.smartwatercoaster.app.core.model.ResourceType
import com.smartwatercoaster.app.core.model.SlotStatus
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import org.json.JSONObject

/**
 * 模拟 BLE 设备故障注入配置（用于单元测试与异常场景验证）。
 */
data class FakeBleFaultConfig(
    val failConnect: Boolean = false,
    val failReminderSave: Boolean = false,
    val failInsufficientStorage: Boolean = false,
    val failDeviceRejectedOnUploadStart: Boolean = false,
    val timeoutOnChunkSequence: Int? = null,
    val timeoutOnceOnChunkSequence: Int? = null,
    val failVerifyCrc: Boolean = false,
    val disconnectOnChunkSequence: Int? = null,
    val wifiProvisionDelayMs: Long = 300L
)

/**
 * 模拟 ESP32 智能水杯垫 BLE 客户端。
 * 完整模拟扫描、连接、设备信息、饮水提醒、三阶段 Wi-Fi 配网、4 图片槽位、10 音频槽位、
 * 分片上传缓冲区、CRC32 校验、提交与取消回滚。
 *
 * 安全约束：严禁打印或记录 Wi-Fi 密码。
 */
class FakeBleClient(
    private val config: BleProtocolConfig = BleProtocolConfig(),
    private val ioDelayMs: Long = 25L,
    var faultConfig: FakeBleFaultConfig = FakeBleFaultConfig(),
    private val scope: CoroutineScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
) : BleClient {

    override val isSimulated: Boolean = true

    private val _scannedDevices = MutableStateFlow<List<BleDevice>>(emptyList())
    override val scannedDevices: StateFlow<List<BleDevice>> = _scannedDevices.asStateFlow()

    private val _isScanning = MutableStateFlow(false)
    override val isScanning: StateFlow<Boolean> = _isScanning.asStateFlow()

    private val _connectionEvents = MutableStateFlow<LowLevelConnectionEvent>(LowLevelConnectionEvent.Disconnected)
    override val connectionEvents: StateFlow<LowLevelConnectionEvent> = _connectionEvents.asStateFlow()

    private val _incomingNotifications = MutableSharedFlow<ByteArray>(extraBufferCapacity = 64)
    override val incomingNotifications: SharedFlow<ByteArray> = _incomingNotifications.asSharedFlow()

    private val stateMutex = Mutex()
    private var scanJob: Job? = null
    private var wifiJob: Job? = null

    private var connectedDevice: BleDevice? = null
    private val capabilities = DeviceCapabilities(
        minReminderMinutes = 5,
        maxReminderMinutes = 180,
        reminderStepMinutes = 5,
        imageSlotCount = 4,
        audioSlotCount = 10,
        supportsWifiProvisioning = true,
        wifi24GhzOnly = true,
        maxChunkBytes = config.defaultChunkSize
    )

    private val storageTotalBytes: Long = 8L * 1024L * 1024L
    private var reminderIntervalMinutes: Int = 45
    private var reminderSettings = ReminderConfig(45)
    private var wifiConnected: Boolean = false
    private var wifiSsid: String? = null

    private val imageSlots = mutableListOf(
        ImageSlotInfo(
            slotType = ImageSlotType.MAIN_BACKGROUND,
            status = SlotStatus.DEFAULT_BUILTIN,
            sizeBytes = 48L * 1024L,
            label = "默认主背景"
        ),
        ImageSlotInfo(
            slotType = ImageSlotType.IDLE_EXPRESSION,
            status = SlotStatus.DEFAULT_BUILTIN,
            sizeBytes = 36L * 1024L,
            label = "默认待机表情"
        ),
        ImageSlotInfo(
            slotType = ImageSlotType.COUNTDOWN_EXPRESSION,
            status = SlotStatus.DEFAULT_BUILTIN,
            sizeBytes = 36L * 1024L,
            label = "默认倒计时表情"
        ),
        ImageSlotInfo(
            slotType = ImageSlotType.REMINDER_EXPRESSION,
            status = SlotStatus.DEFAULT_BUILTIN,
            sizeBytes = 40L * 1024L,
            label = "默认提醒表情"
        )
    )

    private val audioSlots = MutableList(10) { index ->
        if (index < 3) {
            AudioSlotInfo(
                slotIndex = index,
                displayName = com.smartwatercoaster.app.media.ResourcePackageCodec.audioNames[index],
                status = SlotStatus.DEFAULT_BUILTIN,
                durationMs = 2_000L,
                sizeBytes = 32L * 1024L
            )
        } else {
            AudioSlotInfo(
                slotIndex = index,
                displayName = com.smartwatercoaster.app.media.ResourcePackageCodec.audioNames[index],
                status = SlotStatus.EMPTY,
                durationMs = 0L,
                sizeBytes = 0L
            )
        }
    }

    private data class PendingUploadSession(
        val taskId: String,
        val resourceType: ResourceType,
        val slotIndex: Int,
        val totalBytes: Int,
        val expectedCrc32: Long,
        val durationMs: Long?,
        val buffer: ByteArray,
        var verified: Boolean = false
    )

    private val importedResources = mutableMapOf<Int, Long>()
    private var pendingUpload: PendingUploadSession? = null
    private val triggeredOnceTimeouts = mutableSetOf<Int>()

    private val simulatedDevices = listOf(
        BleDevice(
            id = "SIM-AA:BB:CC:00:01",
            name = "SmartCoaster-A1",
            rssi = -54,
            isSimulated = true
        ),
        BleDevice(
            id = "SIM-AA:BB:CC:00:02",
            name = "SmartCoaster-Pro",
            rssi = -63,
            isSimulated = true
        )
    )

    override suspend fun startScan(): AppResult<Unit> {
        scanJob?.cancel()
        _scannedDevices.value = emptyList()
        _isScanning.value = true
        scanJob = scope.launch {
            delay(ioDelayMs.coerceAtLeast(10L))
            _scannedDevices.value = listOf(simulatedDevices[0])
            delay((ioDelayMs * 3).coerceAtLeast(20L))
            if (_isScanning.value) {
                _scannedDevices.value = simulatedDevices
            }
        }
        return AppResult.Success(Unit)
    }

    override suspend fun stopScan() {
        scanJob?.cancel()
        scanJob = null
        _isScanning.value = false
    }

    override suspend fun connect(device: BleDevice): AppResult<Int> {
        stopScan()
        _connectionEvents.value = LowLevelConnectionEvent.Connecting(device)
        if (ioDelayMs > 0L) delay(ioDelayMs)

        if (faultConfig.failConnect) {
            val reason = "模拟连接失败"
            _connectionEvents.value = LowLevelConnectionEvent.ConnectError(device, reason)
            return AppResult.Error(AppError.BleDisconnected(reason))
        }

        stateMutex.withLock {
            connectedDevice = device
            pendingUpload = null
            triggeredOnceTimeouts.clear()
        }
        _connectionEvents.value = LowLevelConnectionEvent.Connected(device, config.requestedMtu)
        return AppResult.Success(config.requestedMtu)
    }

    override suspend fun disconnect() {
        wifiJob?.cancel()
        wifiJob = null
        stateMutex.withLock {
            connectedDevice = null
            pendingUpload = null
        }
        _connectionEvents.value = LowLevelConnectionEvent.Disconnected
    }

    /**
     * 供单元测试与演示使用：主动触发模拟蓝牙异常断连事件。
     */
    suspend fun simulateUnexpectedDisconnect(reason: String = "模拟蓝牙链路意外断开") {
        wifiJob?.cancel()
        wifiJob = null
        val previous = stateMutex.withLock {
            val dev = connectedDevice
            connectedDevice = null
            pendingUpload = null
            dev
        } ?: return
        _connectionEvents.value = LowLevelConnectionEvent.UnexpectedDisconnect(previous, reason)
    }

    override suspend fun writeControl(payload: ByteArray): AppResult<Unit> {
        if (connectedDevice == null) {
            return AppResult.Error(AppError.BleDisconnected())
        }
        val frame = BleProtocolCodec.decodeFrame(payload)
            ?: return AppResult.Error(AppError.ProtocolError("无效的控制命令帧"))

        scope.launch {
            if (ioDelayMs > 0L) delay(ioDelayMs)
            handleControlFrame(frame)
        }
        return AppResult.Success(Unit)
    }

    override suspend fun writeData(payload: ByteArray): AppResult<Unit> {
        if (connectedDevice == null) {
            return AppResult.Error(AppError.BleDisconnected())
        }
        val frame = BleProtocolCodec.decodeFrame(payload)
            ?: return AppResult.Error(AppError.ProtocolError("无效的数据分片帧"))

        scope.launch {
            if (ioDelayMs > 0L) delay(ioDelayMs)
            handleDataChunkFrame(frame)
        }
        return AppResult.Success(Unit)
    }

    private suspend fun handleControlFrame(frame: BleProtocolCodec.DecodedFrame) {
        val reqJson = try {
            JSONObject(frame.payloadAsUtf8())
        } catch (_: Exception) {
            emitControlResp(
                frame.reqId,
                BleProtocolCodec.buildErrorResponse("", BleProtocolCodec.ERR_INVALID_PARAM, "JSON 格式错误")
            )
            return
        }

        val cmd = reqJson.optString("cmd", "")
        when (cmd) {
            BleProtocolCodec.CMD_GET_DEVICE_INFO -> {
                val info = stateMutex.withLock { buildCurrentDeviceInfo() }
                emitControlResp(frame.reqId, BleProtocolCodec.buildDeviceInfoResponse(info))
            }

            BleProtocolCodec.CMD_GET_REMINDER -> {
                val interval = stateMutex.withLock { reminderIntervalMinutes }
                emitControlResp(
                    frame.reqId,
                    BleProtocolCodec.buildReminderResponse(cmd, reminderSettings.copy(intervalMinutes = interval))
                )
            }

            BleProtocolCodec.CMD_SET_REMINDER -> {
                val interval = reqJson.optInt("intervalMinutes", -1)
                if (faultConfig.failReminderSave) {
                    emitControlResp(
                        frame.reqId,
                        BleProtocolCodec.buildErrorResponse(cmd, BleProtocolCodec.ERR_DEVICE_REJECTED, "设备拒绝保存提醒设置")
                    )
                    return
                }
                val validRange = interval in capabilities.minReminderMinutes..capabilities.maxReminderMinutes
                val validStep = (interval - capabilities.minReminderMinutes) % capabilities.reminderStepMinutes == 0
                if (!validRange || !validStep) {
                    emitControlResp(
                        frame.reqId,
                        BleProtocolCodec.buildErrorResponse(
                            cmd,
                            BleProtocolCodec.ERR_INVALID_PARAM,
                            "提醒时长需在 ${capabilities.minReminderMinutes}~${capabilities.maxReminderMinutes} 分钟且步进 ${capabilities.reminderStepMinutes} 分钟"
                        )
                    )
                    return
                }
                stateMutex.withLock { reminderIntervalMinutes = interval; reminderSettings = BleProtocolCodec.parseReminderConfig(reqJson) }
                emitControlResp(
                    frame.reqId,
                    BleProtocolCodec.buildReminderResponse(cmd, reminderSettings.copy(intervalMinutes = interval))
                )
            }

            "cancel_wifi" -> {
                wifiJob?.cancel()
                emitControlResp(frame.reqId, BleProtocolCodec.buildSimpleOkResponse(cmd))
            }
            BleProtocolCodec.CMD_SET_WIFI -> {
                // 安全约束：严禁输出 password
                val ssid = reqJson.optString("ssid", "")
                val password = reqJson.optString("password", "")
                emitControlResp(frame.reqId, BleProtocolCodec.buildSimpleOkResponse(cmd))
                startWifiProvisionSimulation(ssid = ssid, password = password)
            }

            BleProtocolCodec.CMD_GET_SLOTS -> {
                val resourceType = runCatching {
                    ResourceType.valueOf(reqJson.optString("resourceType", "IMAGE"))
                }.getOrDefault(ResourceType.IMAGE)

                val respJson = stateMutex.withLock {
                    when (resourceType) {
                        ResourceType.IMAGE -> BleProtocolCodec.buildImageSlotsResponse(imageSlots.toList())
                        ResourceType.AUDIO -> BleProtocolCodec.buildAudioSlotsResponse(audioSlots.toList())
                        ResourceType.RESOURCE -> BleProtocolCodec.buildSimpleOkResponse(cmd, JSONObject().put("slots", org.json.JSONArray()))
                    }
                }
                emitControlResp(frame.reqId, respJson)
            }

            BleProtocolCodec.CMD_UPLOAD_START -> handleUploadStart(frame.reqId, reqJson)
            BleProtocolCodec.CMD_UPLOAD_VERIFY -> handleUploadVerify(frame.reqId, reqJson)
            BleProtocolCodec.CMD_UPLOAD_COMMIT -> handleUploadCommit(frame.reqId, reqJson)
            BleProtocolCodec.CMD_UPLOAD_CANCEL -> handleUploadCancel(frame.reqId, reqJson)

            else -> {
                emitControlResp(
                    frame.reqId,
                    BleProtocolCodec.buildErrorResponse(cmd, BleProtocolCodec.ERR_INVALID_PARAM, "不支持的命令: $cmd")
                )
            }
        }
    }

    private fun startWifiProvisionSimulation(ssid: String, password: String) {
        wifiJob?.cancel()
        wifiJob = scope.launch {
            val stepDelay = faultConfig.wifiProvisionDelayMs.coerceAtLeast(10L)

            emitEvent(BleProtocolCodec.buildWifiEvent(stage = "accepted", ssid = ssid))
            delay(stepDelay)
            if (connectedDevice == null) return@launch

            emitEvent(BleProtocolCodec.buildWifiEvent(stage = "connecting", ssid = ssid))
            delay(stepDelay)
            if (connectedDevice == null) return@launch

            val shouldFail = ssid.isBlank() ||
                ssid == "FAIL_WIFI" ||
                (password.isNotEmpty() && password.length < 8)

            if (shouldFail) {
                val reason = when {
                    ssid.isBlank() -> "Wi-Fi 名称不能为空"
                    ssid == "FAIL_WIFI" -> "路由器连接被拒绝，请检查 2.4GHz 网络与信号"
                    else -> "Wi-Fi 密码格式无效（需至少 8 位）"
                }
                emitEvent(
                    BleProtocolCodec.buildWifiEvent(
                        stage = "failed",
                        ssid = ssid,
                        errorCode = BleProtocolCodec.ERR_WIFI_FAILED,
                        message = reason
                    )
                )
            } else {
                emitEvent(
                    BleProtocolCodec.buildWifiEvent(
                        stage = "connected",
                        ssid = ssid,
                        ipAddress = "192.168.1.108"
                    )
                )
                delay(stepDelay / 2)
                if (connectedDevice == null) return@launch

                stateMutex.withLock {
                    wifiConnected = true
                    wifiSsid = ssid
                }
                emitEvent(
                    BleProtocolCodec.buildWifiEvent(
                        stage = "saved",
                        ssid = ssid
                    )
                )
            }
        }
    }

    private suspend fun handleUploadStart(reqId: Int, reqJson: JSONObject) {
        val cmd = BleProtocolCodec.CMD_UPLOAD_START
        val taskId = reqJson.optString("taskId", "")
        val resourceType = runCatching {
            ResourceType.valueOf(reqJson.optString("resourceType", ""))
        }.getOrNull()
        val slotIndex = reqJson.optInt("slotIndex", -1)
        val totalBytes = reqJson.optInt("totalBytes", -1)
        val crc32 = reqJson.optLong("crc32", -1L)
        val requestedChunkSize = reqJson.optInt("chunkSize", config.defaultChunkSize)
        val durationMs = if (reqJson.has("durationMs") && !reqJson.isNull("durationMs")) {
            reqJson.optLong("durationMs")
        } else {
            null
        }

        if (taskId.isBlank() || resourceType == null || totalBytes <= 0 || crc32 < 0L) {
            emitControlResp(
                reqId,
                BleProtocolCodec.buildErrorResponse(cmd, BleProtocolCodec.ERR_INVALID_PARAM, "上传参数无效")
            )
            return
        }

        if (faultConfig.failDeviceRejectedOnUploadStart) {
            emitControlResp(
                reqId,
                BleProtocolCodec.buildErrorResponse(cmd, BleProtocolCodec.ERR_DEVICE_REJECTED, "设备拒绝开始上传")
            )
            return
        }

        val responseJson = stateMutex.withLock {
            if (pendingUpload != null && pendingUpload?.taskId != taskId) {
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_TRANSFER_BUSY,
                    "设备当前有未完成的传输任务"
                )
            }

            val validSlot = when (resourceType) {
                ResourceType.IMAGE -> slotIndex in 0 until capabilities.imageSlotCount
                ResourceType.AUDIO -> slotIndex in 0 until capabilities.audioSlotCount
                ResourceType.RESOURCE -> slotIndex in 1..4 || slotIndex in 11..61
            }
            if (!validSlot) {
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_SLOT_INVALID,
                    "无效的目标槽位: $slotIndex"
                )
            }

            val currentFree = calculateStorageFreeBytesLocked()
            val existingSlotSize = when (resourceType) {
                ResourceType.IMAGE -> imageSlots[slotIndex].sizeBytes
                ResourceType.AUDIO -> audioSlots[slotIndex].sizeBytes
                ResourceType.RESOURCE -> importedResources[slotIndex] ?: 0L
            }
            val effectiveAvailable = currentFree - 4096

            if (faultConfig.failInsufficientStorage || totalBytes.toLong() > effectiveAvailable) {
                val extra = JSONObject().apply {
                    put("requiredBytes", totalBytes.toLong())
                    put("availableBytes", if (faultConfig.failInsufficientStorage) 1024L else effectiveAvailable)
                }
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_INSUFFICIENT_STORAGE,
                    "杯垫存储空间不足",
                    extra
                )
            }

            pendingUpload = PendingUploadSession(
                taskId = taskId,
                resourceType = resourceType,
                slotIndex = slotIndex,
                totalBytes = totalBytes,
                expectedCrc32 = crc32,
                durationMs = durationMs,
                buffer = ByteArray(totalBytes)
            )
            val negotiatedChunk = requestedChunkSize.coerceIn(32, capabilities.maxChunkBytes)
            BleProtocolCodec.buildUploadStartResponse(taskId, negotiatedChunk)
        }

        emitControlResp(reqId, responseJson)
    }

    private suspend fun handleDataChunkFrame(frame: BleProtocolCodec.DecodedFrame) {
        val chunk = BleProtocolCodec.decodeDataChunkPayload(frame.payload) ?: return

        if (faultConfig.disconnectOnChunkSequence == chunk.sequence) {
            simulateUnexpectedDisconnect("模拟传输分片 #${chunk.sequence} 时断开连接")
            return
        }

        if (faultConfig.timeoutOnChunkSequence == chunk.sequence) {
            // 故意不回复 ACK 以模拟分片超时
            return
        }

        if (faultConfig.timeoutOnceOnChunkSequence == chunk.sequence) {
            val shouldDrop = stateMutex.withLock {
                if (triggeredOnceTimeouts.add(chunk.sequence)) true else false
            }
            if (shouldDrop) return
        }

        val ackJson = stateMutex.withLock {
            val session = pendingUpload
            if (session == null || session.taskId != chunk.taskId) {
                return@withLock BleProtocolCodec.buildUploadChunkAck(
                    taskId = chunk.taskId,
                    sequence = chunk.sequence,
                    ok = false,
                    code = BleProtocolCodec.ERR_TASK_NOT_FOUND,
                    message = "上传任务不存在"
                )
            }
            if (chunk.offset < 0 || chunk.offset + chunk.data.size > session.buffer.size) {
                return@withLock BleProtocolCodec.buildUploadChunkAck(
                    taskId = chunk.taskId,
                    sequence = chunk.sequence,
                    ok = false,
                    code = BleProtocolCodec.ERR_INVALID_PARAM,
                    message = "分片偏移越界"
                )
            }
            System.arraycopy(chunk.data, 0, session.buffer, chunk.offset, chunk.data.size)
            BleProtocolCodec.buildUploadChunkAck(
                taskId = chunk.taskId,
                sequence = chunk.sequence,
                ok = true
            )
        }

        val ackFrame = BleProtocolCodec.encodeControlFrame(
            msgType = BleProtocolCodec.MSG_DATA_ACK,
            reqId = frame.reqId,
            jsonPayload = ackJson
        )
        _incomingNotifications.tryEmit(ackFrame)
    }

    private suspend fun handleUploadVerify(reqId: Int, reqJson: JSONObject) {
        val cmd = BleProtocolCodec.CMD_UPLOAD_VERIFY
        val taskId = reqJson.optString("taskId", "")
        val expectedCrc32 = reqJson.optLong("crc32", -1L)

        val respJson = stateMutex.withLock {
            val session = pendingUpload
            if (session == null || session.taskId != taskId) {
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_TASK_NOT_FOUND,
                    "未找到待校验的上传任务"
                )
            }
            if (faultConfig.failVerifyCrc) {
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_VERIFICATION_FAILED,
                    "设备 CRC32 校验失败"
                )
            }
            val actualCrc = BleProtocolCodec.computeCrc32(session.buffer)
            if (actualCrc != expectedCrc32 || actualCrc != session.expectedCrc32) {
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_VERIFICATION_FAILED,
                    "资源 CRC32 校验不匹配 (expected=$expectedCrc32, actual=$actualCrc)"
                )
            }
            session.verified = true
            BleProtocolCodec.buildSimpleOkResponse(cmd)
        }
        emitControlResp(reqId, respJson)
    }

    private suspend fun handleUploadCommit(reqId: Int, reqJson: JSONObject) {
        val cmd = BleProtocolCodec.CMD_UPLOAD_COMMIT
        val taskId = reqJson.optString("taskId", "")

        val respJson = stateMutex.withLock {
            val session = pendingUpload
            if (session == null || session.taskId != taskId) {
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_TASK_NOT_FOUND,
                    "未找到待提交的上传任务"
                )
            }
            if (!session.verified) {
                return@withLock BleProtocolCodec.buildErrorResponse(
                    cmd,
                    BleProtocolCodec.ERR_VERIFICATION_FAILED,
                    "资源尚未通过校验，禁止提交"
                )
            }

            when (session.resourceType) {
                ResourceType.RESOURCE -> importedResources[session.slotIndex] = session.totalBytes.toLong()
                ResourceType.IMAGE -> {
                    val slotType = ImageSlotType.fromIndex(session.slotIndex)!!
                    imageSlots[session.slotIndex] = ImageSlotInfo(
                        slotType = slotType,
                        status = SlotStatus.OCCUPIED,
                        sizeBytes = session.totalBytes.toLong(),
                        checksumCrc32 = session.expectedCrc32,
                        label = "自定义图片"
                    )
                }

                ResourceType.AUDIO -> {
                    audioSlots[session.slotIndex] = AudioSlotInfo(
                        slotIndex = session.slotIndex,
                        displayName = "提示音 ${session.slotIndex + 1}",
                        status = SlotStatus.OCCUPIED,
                        durationMs = session.durationMs ?: 0L,
                        sizeBytes = session.totalBytes.toLong(),
                        checksumCrc32 = session.expectedCrc32
                    )
                }
            }
            pendingUpload = null
            BleProtocolCodec.buildSimpleOkResponse(cmd)
        }
        emitControlResp(reqId, respJson)
    }

    private suspend fun handleUploadCancel(reqId: Int, reqJson: JSONObject) {
        val cmd = BleProtocolCodec.CMD_UPLOAD_CANCEL
        val taskId = reqJson.optString("taskId", "")

        stateMutex.withLock {
            if (pendingUpload?.taskId == taskId || taskId.isBlank()) {
                pendingUpload = null
            }
        }
        emitControlResp(reqId, BleProtocolCodec.buildSimpleOkResponse(cmd))
    }

    private fun calculateStorageFreeBytesLocked(): Long {
        val usedImages = imageSlots.sumOf { it.sizeBytes }
        val usedAudios = audioSlots.sumOf { it.sizeBytes }
        return (storageTotalBytes - usedImages - usedAudios - importedResources.values.sum()).coerceAtLeast(0L)
    }

    private fun buildCurrentDeviceInfo(): DeviceInfo {
        val dev = connectedDevice
        val deviceId = if (dev?.id?.endsWith("02") == true) "COASTER-SIM-002" else "COASTER-SIM-001"
        return DeviceInfo(
            deviceId = deviceId,
            deviceName = dev?.name ?: "SmartCoaster-A1",
            firmwareVersion = "v0.1.0-sim",
            imageSpec = ImageSpec(),
            audioSpec = AudioSpec(),
            storageTotalBytes = storageTotalBytes,
            storageFreeBytes = calculateStorageFreeBytesLocked(),
            wifiConnected = wifiConnected,
            wifiSsid = wifiSsid,
            capabilities = capabilities
        )
    }

    private fun emitControlResp(reqId: Int, jsonPayload: String) {
        val frame = BleProtocolCodec.encodeControlFrame(
            msgType = BleProtocolCodec.MSG_CMD_RESP,
            reqId = reqId,
            jsonPayload = jsonPayload
        )
        _incomingNotifications.tryEmit(frame)
    }

    private fun emitEvent(jsonPayload: String) {
        val frame = BleProtocolCodec.encodeControlFrame(
            msgType = BleProtocolCodec.MSG_EVENT,
            reqId = 0,
            jsonPayload = jsonPayload
        )
        _incomingNotifications.tryEmit(frame)
    }
}
