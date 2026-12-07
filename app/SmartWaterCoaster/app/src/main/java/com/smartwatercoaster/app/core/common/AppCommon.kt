package com.smartwatercoaster.app.core.common

import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers

sealed class AppError(open val message: String, open val cause: Throwable? = null) {
    data class BluetoothUnavailable(override val message: String = "当前设备不支持蓝牙") : AppError(message)
    data class BluetoothDisabled(override val message: String = "蓝牙未开启，请先开启蓝牙") : AppError(message)
    data class PermissionDenied(
        val missingPermissions: List<String>,
        override val message: String = "缺少必要的蓝牙权限"
    ) : AppError(message)

    data class BleDisconnected(override val message: String = "蓝牙连接已断开") : AppError(message)
    data class BleTimeout(override val message: String = "设备响应超时") : AppError(message)
    data class DeviceRejected(val code: Int, override val message: String) : AppError(message)
    data class ProtocolError(override val message: String, override val cause: Throwable? = null) : AppError(message, cause)

    data class ValidationError(override val message: String) : AppError(message)
    data class InsufficientStorage(
        val requiredBytes: Long,
        val availableBytes: Long,
        override val message: String = "杯垫存储空间不足"
    ) : AppError(message)

    data class MediaProcessError(override val message: String, override val cause: Throwable? = null) : AppError(message, cause)
    data class TransferBusy(override val message: String = "当前已有资源正在传输中，请稍候") : AppError(message)
    data class VerificationFailed(override val message: String = "设备校验资源失败") : AppError(message)
    data class Cancelled(override val message: String = "操作已取消") : AppError(message)
    data class Unknown(override val message: String = "发生未知错误", override val cause: Throwable? = null) : AppError(message, cause)
}

sealed interface AppResult<out T> {
    data class Success<T>(val data: T) : AppResult<T>
    data class Error(val error: AppError) : AppResult<Nothing>
}

interface DispatchersProvider {
    val main: CoroutineDispatcher
    val io: CoroutineDispatcher
    val default: CoroutineDispatcher
}

class DefaultDispatchersProvider : DispatchersProvider {
    override val main: CoroutineDispatcher = Dispatchers.Main
    override val io: CoroutineDispatcher = Dispatchers.IO
    override val default: CoroutineDispatcher = Dispatchers.Default
}
