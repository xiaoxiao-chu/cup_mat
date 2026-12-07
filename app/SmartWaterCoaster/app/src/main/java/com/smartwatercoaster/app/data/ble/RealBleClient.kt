package com.smartwatercoaster.app.data.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import com.smartwatercoaster.app.core.common.AppError
import com.smartwatercoaster.app.core.common.AppResult
import com.smartwatercoaster.app.core.model.BleDevice
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap

/**
 * 真实 Android BLE 客户端实现。
 * 使用 BluetoothLeScanner + BluetoothGatt，支持 MTU 协商、服务/特征值发现、
 * CCCD Notify 开启、写操作串行队列、API 33+ 兼容与 SecurityException 保护。
 */
class RealBleClient(
    private val context: Context,
    private val config: BleProtocolConfig = BleProtocolConfig()
) : BleClient {

    override val isSimulated: Boolean = false

    private val _scannedDevices = MutableStateFlow<List<BleDevice>>(emptyList())
    override val scannedDevices: StateFlow<List<BleDevice>> = _scannedDevices.asStateFlow()

    private val _isScanning = MutableStateFlow(false)
    override val isScanning: StateFlow<Boolean> = _isScanning.asStateFlow()

    private val _connectionEvents = MutableStateFlow<LowLevelConnectionEvent>(LowLevelConnectionEvent.Disconnected)
    override val connectionEvents: StateFlow<LowLevelConnectionEvent> = _connectionEvents.asStateFlow()

    private val _incomingNotifications = MutableSharedFlow<ByteArray>(extraBufferCapacity = 64)
    override val incomingNotifications: SharedFlow<ByteArray> = _incomingNotifications.asSharedFlow()

    private val bluetoothManager: BluetoothManager?
        get() = context.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager

    private val discoveredMap = ConcurrentHashMap<String, BleDevice>()

    private val writeMutex = Mutex()
    @Volatile
    private var bluetoothGatt: BluetoothGatt? = null
    @Volatile
    private var controlCharacteristic: BluetoothGattCharacteristic? = null
    @Volatile
    private var dataCharacteristic: BluetoothGattCharacteristic? = null
    @Volatile
    private var notifyCharacteristic: BluetoothGattCharacteristic? = null
    @Volatile
    private var currentDevice: BleDevice? = null
    @Volatile
    private var negotiatedMtu: Int = DEFAULT_BLE_MTU
    @Volatile
    private var userInitiatedDisconnect: Boolean = false
    @Volatile
    private var connectDeferred: CompletableDeferred<AppResult<Int>>? = null
    @Volatile
    private var pendingWriteDeferred: CompletableDeferred<Boolean>? = null

    private val scanCallback = object : ScanCallback() {
        @SuppressLint("MissingPermission")
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            handleScanResult(result)
        }

        @SuppressLint("MissingPermission")
        override fun onBatchScanResults(results: MutableList<ScanResult>) {
            results.forEach { handleScanResult(it) }
        }

        override fun onScanFailed(errorCode: Int) {
            _isScanning.value = false
        }
    }

    @SuppressLint("MissingPermission")
    private fun handleScanResult(result: ScanResult) {
        val btDevice = result.device ?: return
        val address = btDevice.address ?: return
        val rawName = try {
            result.scanRecord?.deviceName ?: btDevice.name
        } catch (_: SecurityException) {
            null
        }
        val displayName = rawName?.takeIf { it.isNotBlank() } ?: "BLE-${address.takeLast(5)}"
        val bleDevice = BleDevice(
            id = address,
            name = displayName,
            rssi = result.rssi,
            isSimulated = false
        )
        discoveredMap[address] = bleDevice
        _scannedDevices.value = discoveredMap.values.sortedByDescending { it.rssi }
    }

    private val gattCallback = object : BluetoothGattCallback() {
        @SuppressLint("MissingPermission")
        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
            if (gatt !== bluetoothGatt) {
                if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                    try {
                        gatt.close()
                    } catch (_: SecurityException) {
                    }
                }
                return
            }
            val targetDevice = currentDevice
            when (newState) {
                BluetoothProfile.STATE_CONNECTED -> {
                    if (status == BluetoothGatt.GATT_SUCCESS) {
                        val mtuRequested = try {
                            gatt.requestMtu(config.requestedMtu)
                        } catch (_: SecurityException) {
                            false
                        }
                        if (!mtuRequested) {
                            try {
                                gatt.discoverServices()
                            } catch (e: SecurityException) {
                                failConnectAndClose(gatt, AppError.PermissionDenied(BlePermissionHelper.requiredPermissions()))
                            }
                        }
                    } else {
                        failConnectAndClose(gatt, AppError.BleDisconnected("连接失败 (status=$status)"))
                    }
                }

                BluetoothProfile.STATE_DISCONNECTED -> {
                    pendingWriteDeferred?.complete(false)
                    pendingWriteDeferred = null
                    clearGattReferences(gatt)

                    val pendingConnect = connectDeferred
                    if (pendingConnect != null && pendingConnect.isActive) {
                        val reason = "BLE 连接中断 (status=$status)"
                        pendingConnect.complete(AppResult.Error(AppError.BleDisconnected(reason)))
                        connectDeferred = null
                        if (targetDevice != null) {
                            _connectionEvents.value = LowLevelConnectionEvent.ConnectError(targetDevice, reason)
                        } else {
                            _connectionEvents.value = LowLevelConnectionEvent.Disconnected
                        }
                    } else if (userInitiatedDisconnect || targetDevice == null) {
                        _connectionEvents.value = LowLevelConnectionEvent.Disconnected
                    } else {
                        _connectionEvents.value = LowLevelConnectionEvent.UnexpectedDisconnect(
                            device = targetDevice,
                            reason = "蓝牙连接意外断开 (status=$status)"
                        )
                    }
                }
            }
        }

        @SuppressLint("MissingPermission")
        override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
            if (gatt !== bluetoothGatt) return
            negotiatedMtu = if (status == BluetoothGatt.GATT_SUCCESS) mtu else DEFAULT_BLE_MTU
            try {
                if (!gatt.discoverServices()) {
                    failConnectAndClose(gatt, AppError.ProtocolError("无法启动 GATT 服务发现"))
                }
            } catch (_: SecurityException) {
                failConnectAndClose(gatt, AppError.PermissionDenied(BlePermissionHelper.requiredPermissions()))
            }
        }

        @SuppressLint("MissingPermission")
        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            if (gatt !== bluetoothGatt) return
            if (status != BluetoothGatt.GATT_SUCCESS) {
                failConnectAndClose(gatt, AppError.ProtocolError("发现服务失败 (status=$status)"))
                return
            }
            val service = gatt.getService(config.serviceUuid)
            if (service == null) {
                failConnectAndClose(gatt, AppError.ProtocolError("未找到智能水杯垫 BLE 服务 (${config.serviceUuid})"))
                return
            }
            val ctrlChar = service.getCharacteristic(config.controlWriteUuid)
            val dataChar = service.getCharacteristic(config.dataWriteUuid)
            val ntfChar = service.getCharacteristic(config.notifyUuid)
            if (ctrlChar == null || dataChar == null || ntfChar == null) {
                failConnectAndClose(gatt, AppError.ProtocolError("设备缺少必要的读写或通知特征值"))
                return
            }

            controlCharacteristic = ctrlChar
            dataCharacteristic = dataChar
            notifyCharacteristic = ntfChar

            try {
                gatt.setCharacteristicNotification(ntfChar, true)
                val cccd = ntfChar.getDescriptor(CCCD_UUID)
                if (cccd == null) {
                    completeConnectSuccess()
                    return
                }
                val started = writeCccdDescriptor(gatt, cccd, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
                if (!started) {
                    failConnectAndClose(gatt, AppError.ProtocolError("开启 Notify 通知失败"))
                }
            } catch (_: SecurityException) {
                failConnectAndClose(gatt, AppError.PermissionDenied(BlePermissionHelper.requiredPermissions()))
            }
        }

        override fun onDescriptorWrite(
            gatt: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int
        ) {
            if (gatt !== bluetoothGatt) return
            if (descriptor.uuid == CCCD_UUID) {
                if (status == BluetoothGatt.GATT_SUCCESS) {
                    completeConnectSuccess()
                } else {
                    failConnectAndClose(gatt, AppError.ProtocolError("写入 CCCD 失败 (status=$status)"))
                }
            }
        }

        override fun onCharacteristicWrite(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int
        ) {
            if (gatt !== bluetoothGatt) return
            pendingWriteDeferred?.complete(status == BluetoothGatt.GATT_SUCCESS)
        }

        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray
        ) {
            if (gatt !== bluetoothGatt) return
            if (characteristic.uuid == config.notifyUuid) {
                _incomingNotifications.tryEmit(value.copyOf())
            }
        }

        @Deprecated("Deprecated in API 33")
        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic
        ) {
            if (gatt !== bluetoothGatt) return
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU &&
                characteristic.uuid == config.notifyUuid
            ) {
                @Suppress("DEPRECATION")
                val value = characteristic.value ?: return
                _incomingNotifications.tryEmit(value.copyOf())
            }
        }
    }

    @SuppressLint("MissingPermission")
    override suspend fun startScan(): AppResult<Unit> {
        BlePermissionHelper.checkBluetoothReady(context)?.let { error ->
            return AppResult.Error(error)
        }
        val scanner = bluetoothManager?.adapter?.bluetoothLeScanner
            ?: return AppResult.Error(AppError.BluetoothUnavailable("无法获取 BLE 扫描器"))

        discoveredMap.clear()
        _scannedDevices.value = emptyList()

        return try {
            val settings = ScanSettings.Builder()
                .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
                .build()
            scanner.startScan(null, settings, scanCallback)
            _isScanning.value = true
            AppResult.Success(Unit)
        } catch (_: SecurityException) {
            _isScanning.value = false
            AppResult.Error(AppError.PermissionDenied(BlePermissionHelper.requiredPermissions()))
        } catch (e: Exception) {
            _isScanning.value = false
            AppResult.Error(AppError.Unknown("启动蓝牙扫描失败: ${e.message}", e))
        }
    }

    @SuppressLint("MissingPermission")
    override suspend fun stopScan() {
        if (!_isScanning.value) return
        try {
            bluetoothManager?.adapter?.bluetoothLeScanner?.stopScan(scanCallback)
        } catch (_: SecurityException) {
            // 忽略停止扫描时的权限异常
        } catch (_: Exception) {
            // 忽略蓝牙关闭导致的异常
        } finally {
            _isScanning.value = false
        }
    }

    @SuppressLint("MissingPermission")
    override suspend fun connect(device: BleDevice): AppResult<Int> {
        BlePermissionHelper.checkBluetoothReady(context)?.let { error ->
            return AppResult.Error(error)
        }
        stopScan()
        disconnect()

        val adapter = bluetoothManager?.adapter
            ?: return AppResult.Error(AppError.BluetoothUnavailable())

        val btDevice = try {
            adapter.getRemoteDevice(device.id)
        } catch (e: IllegalArgumentException) {
            return AppResult.Error(AppError.ValidationError("无效的蓝牙设备地址: ${device.id}"))
        }

        userInitiatedDisconnect = false
        currentDevice = device
        negotiatedMtu = DEFAULT_BLE_MTU
        _connectionEvents.value = LowLevelConnectionEvent.Connecting(device)

        val deferred = CompletableDeferred<AppResult<Int>>()
        connectDeferred = deferred

        try {
            bluetoothGatt = btDevice.connectGatt(context, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
            if (bluetoothGatt == null) {
                connectDeferred = null
                _connectionEvents.value = LowLevelConnectionEvent.ConnectError(device, "无法创建 GATT 连接")
                return AppResult.Error(AppError.BleDisconnected("无法创建 GATT 连接"))
            }
        } catch (_: SecurityException) {
            connectDeferred = null
            _connectionEvents.value = LowLevelConnectionEvent.Disconnected
            return AppResult.Error(AppError.PermissionDenied(BlePermissionHelper.requiredPermissions()))
        }

        val result = withTimeoutOrNull(config.commandTimeoutMs * 3L) {
            deferred.await()
        }
        if (result == null) {
            connectDeferred = null
            disconnect()
            val timeoutErr = AppError.BleTimeout("连接水杯垫超时")
            _connectionEvents.value = LowLevelConnectionEvent.ConnectError(device, timeoutErr.message)
            return AppResult.Error(timeoutErr)
        }
        return result
    }

    @SuppressLint("MissingPermission")
    override suspend fun disconnect() {
        userInitiatedDisconnect = true
        pendingWriteDeferred?.complete(false)
        pendingWriteDeferred = null
        connectDeferred?.cancel()
        connectDeferred = null

        val gatt = bluetoothGatt
        bluetoothGatt = null
        controlCharacteristic = null
        dataCharacteristic = null
        notifyCharacteristic = null
        currentDevice = null

        if (gatt != null) {
            try {
                gatt.disconnect()
            } catch (_: SecurityException) {
            }
            try {
                gatt.close()
            } catch (_: SecurityException) {
            }
        }
        _connectionEvents.value = LowLevelConnectionEvent.Disconnected
    }

    override suspend fun writeControl(payload: ByteArray): AppResult<Unit> {
        val char = controlCharacteristic ?: return AppResult.Error(AppError.BleDisconnected())
        return writeCharacteristicInternal(
            characteristic = char,
            payload = payload,
            writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        )
    }

    override suspend fun writeData(payload: ByteArray): AppResult<Unit> {
        val char = dataCharacteristic ?: return AppResult.Error(AppError.BleDisconnected())
        val writeType = if ((char.properties and BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0) {
            BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        } else {
            BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        }
        return writeCharacteristicInternal(
            characteristic = char,
            payload = payload,
            writeType = writeType
        )
    }

    private suspend fun writeCharacteristicInternal(
        characteristic: BluetoothGattCharacteristic,
        payload: ByteArray,
        writeType: Int
    ): AppResult<Unit> = writeMutex.withLock {
        val gatt = bluetoothGatt ?: return AppResult.Error(AppError.BleDisconnected())
        val maxPacketBytes = (negotiatedMtu - 3).coerceAtLeast(20)
        var offset = 0

        while (offset < payload.size) {
            val end = (offset + maxPacketBytes).coerceAtMost(payload.size)
            val segment = if (offset == 0 && end == payload.size) {
                payload
            } else {
                payload.copyOfRange(offset, end)
            }

            val writeDeferred = CompletableDeferred<Boolean>()
            pendingWriteDeferred = writeDeferred

            val initiated = try {
                writeCharacteristicCompat(gatt, characteristic, segment, writeType)
            } catch (_: SecurityException) {
                pendingWriteDeferred = null
                return AppResult.Error(AppError.PermissionDenied(BlePermissionHelper.requiredPermissions()))
            }

            if (!initiated) {
                pendingWriteDeferred = null
                return AppResult.Error(AppError.BleDisconnected("写入 BLE 特征值失败"))
            }

            val ok = withTimeoutOrNull(config.commandTimeoutMs) {
                writeDeferred.await()
            }
            pendingWriteDeferred = null

            when (ok) {
                true -> offset = end
                false -> return AppResult.Error(AppError.BleDisconnected("BLE 写入回调失败"))
                null -> return AppResult.Error(AppError.BleTimeout("BLE 写入超时"))
            }
        }

        return AppResult.Success(Unit)
    }

    @SuppressLint("MissingPermission")
    private fun writeCharacteristicCompat(
        gatt: BluetoothGatt,
        characteristic: BluetoothGattCharacteristic,
        payload: ByteArray,
        writeType: Int
    ): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeCharacteristic(characteristic, payload, writeType) == BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            characteristic.writeType = writeType
            @Suppress("DEPRECATION")
            characteristic.value = payload
            @Suppress("DEPRECATION")
            gatt.writeCharacteristic(characteristic)
        }
    }

    @SuppressLint("MissingPermission")
    private fun writeCccdDescriptor(
        gatt: BluetoothGatt,
        descriptor: BluetoothGattDescriptor,
        value: ByteArray
    ): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeDescriptor(descriptor, value) == BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            descriptor.value = value
            @Suppress("DEPRECATION")
            gatt.writeDescriptor(descriptor)
        }
    }

    private fun completeConnectSuccess() {
        val device = currentDevice ?: return
        _connectionEvents.value = LowLevelConnectionEvent.Connected(device, negotiatedMtu)
        connectDeferred?.complete(AppResult.Success(negotiatedMtu))
        connectDeferred = null
    }

    @SuppressLint("MissingPermission")
    private fun failConnectAndClose(gatt: BluetoothGatt, error: AppError) {
        val device = currentDevice
        clearGattReferences(gatt)
        connectDeferred?.complete(AppResult.Error(error))
        connectDeferred = null
        if (device != null) {
            _connectionEvents.value = LowLevelConnectionEvent.ConnectError(device, error.message)
        } else {
            _connectionEvents.value = LowLevelConnectionEvent.Disconnected
        }
    }

    @SuppressLint("MissingPermission")
    private fun clearGattReferences(gatt: BluetoothGatt) {
        if (bluetoothGatt === gatt) {
            bluetoothGatt = null
            controlCharacteristic = null
            dataCharacteristic = null
            notifyCharacteristic = null
            currentDevice = null
        }
        try {
            gatt.close()
        } catch (_: SecurityException) {
        }
    }

    companion object {
        private const val DEFAULT_BLE_MTU = 23
        private val CCCD_UUID: UUID = UUID.fromString("00002902-0000-1000-8000-00805F9B34FB")
    }
}
