package com.smartwatercoaster.app.data.ble

import com.smartwatercoaster.app.core.model.AudioFormat
import com.smartwatercoaster.app.core.model.AudioSlotInfo
import com.smartwatercoaster.app.core.model.AudioSpec
import com.smartwatercoaster.app.core.model.DeviceCapabilities
import com.smartwatercoaster.app.core.model.DeviceInfo
import com.smartwatercoaster.app.core.model.ImageFormat
import com.smartwatercoaster.app.core.model.ImageSlotInfo
import com.smartwatercoaster.app.core.model.ImageSlotType
import com.smartwatercoaster.app.core.model.ImageSpec
import com.smartwatercoaster.app.core.model.ReminderConfig
import com.smartwatercoaster.app.core.model.ResourceType
import com.smartwatercoaster.app.core.model.SlotStatus
import com.smartwatercoaster.app.core.model.WifiProvisionRequest
import com.smartwatercoaster.app.core.model.WifiProvisionState
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

/**
 * 暂定 v0.1-draft BLE 通信协议编解码器。
 *
 * 帧结构：
 * [0..1]   Magic       : 0xAA, 0x55
 * [2]      Version     : 0x01
 * [3]      MsgType     : 0x01 CMD_REQ | 0x02 CMD_RESP | 0x03 EVENT | 0x04 DATA_CHUNK | 0x05 DATA_ACK
 * [4..5]   ReqId/Seq   : UInt16 Big-Endian
 * [6..7]   PayloadLen  : UInt16 Big-Endian
 * [8..8+N) Payload     : N bytes (UTF-8 JSON 或 DATA_CHUNK 二进制载荷)
 * [8+N..9+N] CRC16     : CRC16-CCITT (Big-Endian, 校验范围 0..7+N)
 *
 * 安全约束：严禁打印或记录包含 Wi-Fi 密码的原始 JSON 载荷。
 */
object BleProtocolCodec {

    const val MAGIC_0: Byte = 0xAA.toByte()
    const val MAGIC_1: Byte = 0x55.toByte()
    const val PROTOCOL_VERSION: Byte = 0x01

    const val MSG_CMD_REQ: Byte = 0x01
    const val MSG_CMD_RESP: Byte = 0x02
    const val MSG_EVENT: Byte = 0x03
    const val MSG_DATA_CHUNK: Byte = 0x04
    const val MSG_DATA_ACK: Byte = 0x05

    private const val HEADER_SIZE = 8
    private const val FOOTER_SIZE = 2
    private const val MIN_FRAME_SIZE = HEADER_SIZE + FOOTER_SIZE

    // 命令名称常量
    const val CMD_GET_DEVICE_INFO = "get_device_info"
    const val CMD_GET_REMINDER = "get_reminder"
    const val CMD_SET_REMINDER = "set_reminder"
    const val CMD_SET_WIFI = "set_wifi"
    const val CMD_GET_SLOTS = "get_slots"
    const val CMD_UPLOAD_START = "upload_start"
    const val CMD_UPLOAD_CHUNK = "upload_chunk"
    const val CMD_UPLOAD_VERIFY = "upload_verify"
    const val CMD_UPLOAD_COMMIT = "upload_commit"
    const val CMD_UPLOAD_CANCEL = "upload_cancel"

    // 事件名称常量
    const val EVENT_WIFI_STATUS = "wifi_status"

    // 协议错误码
    const val ERR_OK = 0
    const val ERR_INVALID_PARAM = 1001
    const val ERR_INSUFFICIENT_STORAGE = 1002
    const val ERR_VERIFICATION_FAILED = 1003
    const val ERR_TRANSFER_BUSY = 1004
    const val ERR_TASK_NOT_FOUND = 1005
    const val ERR_SLOT_INVALID = 1006
    const val ERR_WIFI_FAILED = 1007
    const val ERR_DEVICE_REJECTED = 1008

    data class DecodedFrame(
        val version: Byte,
        val msgType: Byte,
        val reqId: Int,
        val payload: ByteArray
    ) {
        fun payloadAsUtf8(): String = payload.toString(Charsets.UTF_8)

        override fun equals(other: Any?): Boolean {
            if (this === other) return true
            if (other !is DecodedFrame) return false
            return version == other.version &&
                msgType == other.msgType &&
                reqId == other.reqId &&
                payload.contentEquals(other.payload)
        }

        override fun hashCode(): Int {
            var result = version.toInt()
            result = 31 * result + msgType.toInt()
            result = 31 * result + reqId
            result = 31 * result + payload.contentHashCode()
            return result
        }
    }

    data class DecodedDataChunk(
        val taskId: String,
        val sequence: Int,
        val offset: Int,
        val data: ByteArray
    ) {
        override fun equals(other: Any?): Boolean {
            if (this === other) return true
            if (other !is DecodedDataChunk) return false
            return taskId == other.taskId &&
                sequence == other.sequence &&
                offset == other.offset &&
                data.contentEquals(other.data)
        }

        override fun hashCode(): Int {
            var result = taskId.hashCode()
            result = 31 * result + sequence
            result = 31 * result + offset
            result = 31 * result + data.contentHashCode()
            return result
        }
    }

    data class ProtocolResponse(
        val cmd: String,
        val ok: Boolean,
        val code: Int,
        val message: String,
        val data: JSONObject?
    )

    // ==================== 帧编码 / 解码 ====================

    fun encodeFrame(msgType: Byte, reqId: Int, payload: ByteArray): ByteArray {
        require(reqId in 0..0xFFFF) { "reqId out of uint16 range: $reqId" }
        require(payload.size <= 2048) { "payload too large: ${payload.size}" }

        val totalSize = HEADER_SIZE + payload.size + FOOTER_SIZE
        val buffer = ByteBuffer.allocate(totalSize).order(ByteOrder.BIG_ENDIAN)
        buffer.put(MAGIC_0)
        buffer.put(MAGIC_1)
        buffer.put(PROTOCOL_VERSION)
        buffer.put(msgType)
        buffer.putShort(reqId.toShort())
        buffer.putShort(payload.size.toShort())
        buffer.put(payload)

        val raw = buffer.array()
        val crc16 = computeCrc16Ccitt(raw, 0, HEADER_SIZE + payload.size)
        raw[HEADER_SIZE + payload.size] = ((crc16 ushr 8) and 0xFF).toByte()
        raw[HEADER_SIZE + payload.size + 1] = (crc16 and 0xFF).toByte()
        return raw
    }

    fun encodeControlFrame(msgType: Byte, reqId: Int, jsonPayload: String): ByteArray {
        return encodeFrame(msgType, reqId, jsonPayload.toByteArray(Charsets.UTF_8))
    }

    fun encodeDataChunkFrame(
        reqId: Int,
        taskId: String,
        sequence: Int,
        offset: Int,
        chunkData: ByteArray
    ): ByteArray {
        val taskIdBytes = taskId.toByteArray(Charsets.UTF_8)
        require(taskIdBytes.size in 1..32) { "taskId too long: ${taskIdBytes.size}" }
        require(chunkData.size in 1..180) { "chunkData too large: ${chunkData.size}" }

        val out = ByteArrayOutputStream(1 + taskIdBytes.size + 4 + 4 + 2 + chunkData.size)
        out.write(taskIdBytes.size and 0xFF)
        out.write(taskIdBytes)

        val meta = ByteBuffer.allocate(10).order(ByteOrder.BIG_ENDIAN)
        meta.putInt(sequence)
        meta.putInt(offset)
        meta.putShort(chunkData.size.toShort())
        out.write(meta.array())
        out.write(chunkData)

        return encodeFrame(MSG_DATA_CHUNK, reqId, out.toByteArray())
    }

    fun decodeDataChunkPayload(payload: ByteArray): DecodedDataChunk? {
        if (payload.size < 1 + 10) return null
        val taskIdLen = payload[0].toInt() and 0xFF
        val headerEnd = 1 + taskIdLen + 10
        if (payload.size < headerEnd) return null

        val taskId = String(payload, 1, taskIdLen, Charsets.UTF_8)
        val meta = ByteBuffer.wrap(payload, 1 + taskIdLen, 10).order(ByteOrder.BIG_ENDIAN)
        val sequence = meta.int
        val offset = meta.int
        val dataLen = meta.short.toInt() and 0xFFFF
        if (headerEnd + dataLen != payload.size) return null

        val data = payload.copyOfRange(headerEnd, headerEnd + dataLen)
        return DecodedDataChunk(
            taskId = taskId,
            sequence = sequence,
            offset = offset,
            data = data
        )
    }

    fun decodeFrame(bytes: ByteArray): DecodedFrame? {
        if (bytes.size < MIN_FRAME_SIZE) return null
        if (bytes[0] != MAGIC_0 || bytes[1] != MAGIC_1) return null
        val version = bytes[2]
        if (version != PROTOCOL_VERSION) return null

        val msgType = bytes[3]
        val reqId = ((bytes[4].toInt() and 0xFF) shl 8) or (bytes[5].toInt() and 0xFF)
        val payloadLen = ((bytes[6].toInt() and 0xFF) shl 8) or (bytes[7].toInt() and 0xFF)

        val expectedTotal = HEADER_SIZE + payloadLen + FOOTER_SIZE
        if (bytes.size != expectedTotal) return null

        val receivedCrc = ((bytes[HEADER_SIZE + payloadLen].toInt() and 0xFF) shl 8) or
            (bytes[HEADER_SIZE + payloadLen + 1].toInt() and 0xFF)
        val calculatedCrc = computeCrc16Ccitt(bytes, 0, HEADER_SIZE + payloadLen)
        if (receivedCrc != calculatedCrc) return null

        val payload = bytes.copyOfRange(HEADER_SIZE, HEADER_SIZE + payloadLen)
        return DecodedFrame(
            version = version,
            msgType = msgType,
            reqId = reqId,
            payload = payload
        )
    }

    // ==================== CRC 校验工具 ====================

    fun computeCrc16Ccitt(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): Int {
        var crc = 0xFFFF
        for (i in offset until (offset + length)) {
            crc = crc xor ((data[i].toInt() and 0xFF) shl 8)
            for (bit in 0 until 8) {
                crc = if ((crc and 0x8000) != 0) {
                    ((crc shl 1) xor 0x1021) and 0xFFFF
                } else {
                    (crc shl 1) and 0xFFFF
                }
            }
        }
        return crc and 0xFFFF
    }

    fun computeCrc32(bytes: ByteArray): Long {
        val crc = CRC32()
        crc.update(bytes)
        return crc.value
    }

    // ==================== 通用响应构建与解析 ====================

    fun buildSimpleOkResponse(cmd: String, data: JSONObject? = null): String {
        return JSONObject().apply {
            put("cmd", cmd)
            put("ok", true)
            put("code", ERR_OK)
            put("message", "OK")
            if (data != null) put("data", data)
        }.toString()
    }

    fun buildErrorResponse(
        cmd: String,
        code: Int,
        message: String,
        data: JSONObject? = null
    ): String {
        return JSONObject().apply {
            put("cmd", cmd)
            put("ok", false)
            put("code", code)
            put("message", message)
            if (data != null) put("data", data)
        }.toString()
    }

    fun parseResponseEnvelope(jsonString: String): ProtocolResponse? {
        return try {
            val obj = JSONObject(jsonString)
            ProtocolResponse(
                cmd = obj.optString("cmd", ""),
                ok = obj.optBoolean("ok", false),
                code = obj.optInt("code", if (obj.optBoolean("ok", false)) ERR_OK else ERR_DEVICE_REJECTED),
                message = obj.optString("message", ""),
                data = obj.optJSONObject("data")
            )
        } catch (_: Exception) {
            null
        }
    }

    // ==================== 1. get_device_info ====================

    fun buildGetDeviceInfoRequest(): String {
        return JSONObject().apply {
            put("cmd", CMD_GET_DEVICE_INFO)
        }.toString()
    }

    fun buildDeviceInfoResponse(info: DeviceInfo): String {
        val data = JSONObject().apply {
            put("deviceId", info.deviceId)
            put("deviceName", info.deviceName)
            put("firmwareVersion", info.firmwareVersion)
            put("storageTotalBytes", info.storageTotalBytes)
            put("storageFreeBytes", info.storageFreeBytes)
            put("wifiConnected", info.wifiConnected)
            if (info.wifiSsid != null) put("wifiSsid", info.wifiSsid)
            put("imageSpec", JSONObject().apply {
                put("widthPx", info.imageSpec.widthPx)
                put("heightPx", info.imageSpec.heightPx)
                put("format", info.imageSpec.format.name)
                put("maxBytes", info.imageSpec.maxBytes)
            })
            put("audioSpec", JSONObject().apply {
                put("format", info.audioSpec.format.name)
                put("sampleRateHz", info.audioSpec.sampleRateHz)
                put("bitsPerSample", info.audioSpec.bitsPerSample)
                put("channels", info.audioSpec.channels)
                put("maxDurationMs", info.audioSpec.maxDurationMs)
                put("maxBytes", info.audioSpec.maxBytes)
            })
            put("capabilities", JSONObject().apply {
                put("minReminderMinutes", info.capabilities.minReminderMinutes)
                put("maxReminderMinutes", info.capabilities.maxReminderMinutes)
                put("reminderStepMinutes", info.capabilities.reminderStepMinutes)
                put("imageSlotCount", info.capabilities.imageSlotCount)
                put("audioSlotCount", info.capabilities.audioSlotCount)
                put("supportsWifiProvisioning", info.capabilities.supportsWifiProvisioning)
                put("wifi24GhzOnly", info.capabilities.wifi24GhzOnly)
                put("maxChunkBytes", info.capabilities.maxChunkBytes)
            })
        }
        return buildSimpleOkResponse(CMD_GET_DEVICE_INFO, data)
    }

    fun parseDeviceInfo(data: JSONObject): DeviceInfo {
        val imgObj = data.optJSONObject("imageSpec")
        val imageSpec = if (imgObj != null) {
            ImageSpec(
                widthPx = imgObj.optInt("widthPx", 428),
                heightPx = imgObj.optInt("heightPx", 142),
                format = runCatching { ImageFormat.valueOf(imgObj.optString("format", "RGB565")) }
                    .getOrDefault(ImageFormat.RGB565),
                maxBytes = imgObj.optInt("maxBytes", 128 * 1024)
            )
        } else {
            ImageSpec()
        }

        val audObj = data.optJSONObject("audioSpec")
        val audioSpec = if (audObj != null) {
            AudioSpec(
                format = runCatching { AudioFormat.valueOf(audObj.optString("format", "PCM_WAV")) }
                    .getOrDefault(AudioFormat.PCM_WAV),
                sampleRateHz = audObj.optInt("sampleRateHz", 22_050),
                bitsPerSample = audObj.optInt("bitsPerSample", 16),
                channels = audObj.optInt("channels", 1),
                maxDurationMs = audObj.optLong("maxDurationMs", 10_000L),
                maxBytes = audObj.optInt("maxBytes", 320 * 1024)
            )
        } else {
            AudioSpec()
        }

        val capObj = data.optJSONObject("capabilities")
        val capabilities = if (capObj != null) {
            DeviceCapabilities(
                minReminderMinutes = capObj.optInt("minReminderMinutes", 5),
                maxReminderMinutes = capObj.optInt("maxReminderMinutes", 180),
                reminderStepMinutes = capObj.optInt("reminderStepMinutes", 5),
                imageSlotCount = capObj.optInt("imageSlotCount", 4),
                audioSlotCount = capObj.optInt("audioSlotCount", 10),
                supportsWifiProvisioning = capObj.optBoolean("supportsWifiProvisioning", true),
                wifi24GhzOnly = capObj.optBoolean("wifi24GhzOnly", true),
                maxChunkBytes = capObj.optInt("maxChunkBytes", 180)
            )
        } else {
            DeviceCapabilities()
        }

        val ssidRaw = if (data.has("wifiSsid") && !data.isNull("wifiSsid")) {
            data.optString("wifiSsid").takeIf { it.isNotEmpty() }
        } else {
            null
        }

        return DeviceInfo(
            deviceId = data.optString("deviceId", "UNKNOWN"),
            deviceName = data.optString("deviceName", "SmartCoaster"),
            firmwareVersion = data.optString("firmwareVersion", "0.1.0"),
            imageSpec = imageSpec,
            audioSpec = audioSpec,
            storageTotalBytes = data.optLong("storageTotalBytes", 4L * 1024L * 1024L),
            storageFreeBytes = data.optLong("storageFreeBytes", 2L * 1024L * 1024L),
            wifiConnected = data.optBoolean("wifiConnected", false),
            wifiSsid = ssidRaw,
            runState = data.optString("runState", "IDLE"),
            remainingSeconds = data.optInt("remainingSeconds", 0),
            internalTemperatureC = if (data.has("internalTemperatureC")) data.optDouble("internalTemperatureC").toFloat() else null,
            overheat = data.optBoolean("overheat", false), displayReady = data.optBoolean("displayReady", false),
            resourceStorageReady = data.optBoolean("resourceStorageReady", true),
            weatherCity = data.optString("weatherCity").takeIf { it.isNotBlank() },
            weatherTemperatureC = if (data.has("weatherTemperatureC")) data.optDouble("weatherTemperatureC").toFloat() else null,
            humidityPercent = if (data.has("humidityPercent")) data.optDouble("humidityPercent").toFloat() else null,
            capabilities = capabilities
        )
    }

    // ==================== 2 & 3. get_reminder / set_reminder ====================

    fun buildGetReminderRequest(): String {
        return JSONObject().apply {
            put("cmd", CMD_GET_REMINDER)
        }.toString()
    }

    fun buildSetReminderRequest(config: ReminderConfig): String {
        return JSONObject().apply {
            put("cmd", CMD_SET_REMINDER)
            put("intervalMinutes", config.intervalMinutes)
            put("volume", config.volume)
            put("brightness", config.brightness)
            put("lightMode", config.lightMode)
            put("nightEnabled", config.nightEnabled)
            put("city", config.city)
        }.toString()
    }

    fun buildReminderResponse(cmd: String, config: ReminderConfig): String {
        val data = JSONObject().apply {
            put("intervalMinutes", config.intervalMinutes)
            put("volume", config.volume)
            put("brightness", config.brightness)
            put("lightMode", config.lightMode)
            put("nightEnabled", config.nightEnabled)
            put("city", config.city)
        }
        return buildSimpleOkResponse(cmd, data)
    }

    fun parseReminderConfig(data: JSONObject): ReminderConfig {
        return ReminderConfig(intervalMinutes = data.optInt("intervalMinutes", 45),
            volume = data.optInt("volume", 80), brightness = data.optInt("brightness", 60),
            lightMode = data.optInt("lightMode", 2), nightEnabled = data.optBoolean("nightEnabled", true),
            city = data.optString("city", "武汉"))
    }

    // ==================== 4. set_wifi (严禁日志输出密码) ====================

    fun buildSetWifiRequest(request: WifiProvisionRequest): String {
        return JSONObject().apply {
            put("cmd", CMD_SET_WIFI)
            put("ssid", request.ssid)
            put("password", request.password)
        }.toString()
    }

    fun buildWifiEvent(
        stage: String,
        ssid: String? = null,
        ipAddress: String? = null,
        errorCode: Int? = null,
        message: String? = null
    ): String {
        return JSONObject().apply {
            put("event", EVENT_WIFI_STATUS)
            put("stage", stage)
            if (ssid != null) put("ssid", ssid)
            if (ipAddress != null) put("ipAddress", ipAddress)
            if (errorCode != null) put("errorCode", errorCode)
            if (message != null) put("message", message)
        }.toString()
    }

    fun parseWifiEvent(json: JSONObject): WifiProvisionState? {
        if (json.optString("event") != EVENT_WIFI_STATUS) return null
        return when (json.optString("stage")) {
            "accepted" -> WifiProvisionState.Accepted
            "connecting" -> WifiProvisionState.Connecting
            "connected" -> WifiProvisionState.Connected(
                ipAddress = json.optString("ipAddress").takeIf { it.isNotEmpty() }
            )
            "saved" -> WifiProvisionState.Saved(
                ssid = json.optString("ssid", "")
            )
            "failed" -> WifiProvisionState.Failed(
                reason = json.optString("message", "Wi-Fi 配网失败"),
                errorCode = if (json.has("errorCode") && !json.isNull("errorCode")) json.optInt("errorCode") else null
            )
            else -> null
        }
    }

    // ==================== 5. get_slots ====================

    fun buildGetSlotsRequest(resourceType: ResourceType): String {
        return JSONObject().apply {
            put("cmd", CMD_GET_SLOTS)
            put("resourceType", resourceType.name)
        }.toString()
    }

    fun buildImageSlotsResponse(slots: List<ImageSlotInfo>): String {
        val arr = JSONArray()
        slots.forEach { slot ->
            arr.put(JSONObject().apply {
                put("slotIndex", slot.slotType.slotIndex)
                put("status", slot.status.name)
                put("sizeBytes", slot.sizeBytes)
                if (slot.checksumCrc32 != null) put("checksumCrc32", slot.checksumCrc32)
                if (slot.label != null) put("label", slot.label)
            })
        }
        val data = JSONObject().apply {
            put("resourceType", ResourceType.IMAGE.name)
            put("slots", arr)
        }
        return buildSimpleOkResponse(CMD_GET_SLOTS, data)
    }

    fun buildAudioSlotsResponse(slots: List<AudioSlotInfo>): String {
        val arr = JSONArray()
        slots.forEach { slot ->
            arr.put(JSONObject().apply {
                put("slotIndex", slot.slotIndex)
                put("displayName", slot.displayName)
                put("status", slot.status.name)
                put("durationMs", slot.durationMs)
                put("sizeBytes", slot.sizeBytes)
                if (slot.checksumCrc32 != null) put("checksumCrc32", slot.checksumCrc32)
            })
        }
        val data = JSONObject().apply {
            put("resourceType", ResourceType.AUDIO.name)
            put("slots", arr)
        }
        return buildSimpleOkResponse(CMD_GET_SLOTS, data)
    }

    fun parseImageSlots(data: JSONObject): List<ImageSlotInfo> {
        val arr = data.optJSONArray("slots") ?: return emptyList()
        val list = mutableListOf<ImageSlotInfo>()
        for (i in 0 until arr.length()) {
            val item = arr.optJSONObject(i) ?: continue
            val slotIndex = item.optInt("slotIndex", -1)
            val slotType = ImageSlotType.fromIndex(slotIndex) ?: continue
            val status = runCatching { SlotStatus.valueOf(item.optString("status", "EMPTY")) }
                .getOrDefault(SlotStatus.EMPTY)
            val crc = if (item.has("checksumCrc32") && !item.isNull("checksumCrc32")) {
                item.optLong("checksumCrc32")
            } else {
                null
            }
            val label = if (item.has("label") && !item.isNull("label")) {
                item.optString("label").takeIf { it.isNotEmpty() }
            } else {
                null
            }
            list.add(
                ImageSlotInfo(
                    slotType = slotType,
                    status = status,
                    sizeBytes = item.optLong("sizeBytes", 0L),
                    checksumCrc32 = crc,
                    label = label
                )
            )
        }
        return list.sortedBy { it.slotType.slotIndex }
    }

    fun parseAudioSlots(data: JSONObject): List<AudioSlotInfo> {
        val arr = data.optJSONArray("slots") ?: return emptyList()
        val list = mutableListOf<AudioSlotInfo>()
        for (i in 0 until arr.length()) {
            val item = arr.optJSONObject(i) ?: continue
            val slotIndex = item.optInt("slotIndex", -1)
            if (slotIndex < 0) continue
            val status = runCatching { SlotStatus.valueOf(item.optString("status", "EMPTY")) }
                .getOrDefault(SlotStatus.EMPTY)
            val crc = if (item.has("checksumCrc32") && !item.isNull("checksumCrc32")) {
                item.optLong("checksumCrc32")
            } else {
                null
            }
            val displayName = item.optString("displayName", "提示音 ${slotIndex + 1}")
            list.add(
                AudioSlotInfo(
                    slotIndex = slotIndex,
                    displayName = displayName,
                    status = status,
                    durationMs = item.optLong("durationMs", 0L),
                    sizeBytes = item.optLong("sizeBytes", 0L),
                    checksumCrc32 = crc
                )
            )
        }
        return list.sortedBy { it.slotIndex }
    }

    // ==================== 6..10. upload_start / chunk / verify / commit / cancel ====================

    fun buildUploadStartRequest(params: UploadStartParams): String {
        return JSONObject().apply {
            put("cmd", CMD_UPLOAD_START)
            put("taskId", params.taskId)
            put("resourceType", params.resourceType.name)
            put("slotIndex", params.slotIndex)
            put("totalBytes", params.totalBytes)
            put("crc32", params.crc32)
            put("chunkSize", params.chunkSize)
            if (params.durationMs != null) put("durationMs", params.durationMs)
        }.toString()
    }

    fun buildUploadStartResponse(taskId: String, negotiatedChunkSize: Int): String {
        val data = JSONObject().apply {
            put("taskId", taskId)
            put("chunkSize", negotiatedChunkSize)
        }
        return buildSimpleOkResponse(CMD_UPLOAD_START, data)
    }

    fun buildUploadChunkAck(
        taskId: String,
        sequence: Int,
        ok: Boolean = true,
        code: Int = ERR_OK,
        message: String = "OK"
    ): String {
        return JSONObject().apply {
            put("cmd", CMD_UPLOAD_CHUNK)
            put("ok", ok)
            put("code", code)
            put("message", message)
            put("data", JSONObject().apply {
                put("taskId", taskId)
                put("sequence", sequence)
            })
        }.toString()
    }

    fun buildUploadVerifyRequest(taskId: String, crc32: Long): String {
        return JSONObject().apply {
            put("cmd", CMD_UPLOAD_VERIFY)
            put("taskId", taskId)
            put("crc32", crc32)
        }.toString()
    }

    fun buildUploadCommitRequest(taskId: String): String {
        return JSONObject().apply {
            put("cmd", CMD_UPLOAD_COMMIT)
            put("taskId", taskId)
        }.toString()
    }

    fun buildUploadCancelRequest(taskId: String): String {
        return JSONObject().apply {
            put("cmd", CMD_UPLOAD_CANCEL)
            put("taskId", taskId)
        }.toString()
    }
}
