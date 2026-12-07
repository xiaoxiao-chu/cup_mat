package com.smartwatercoaster.app.data.ble

import android.Manifest
import android.bluetooth.BluetoothManager
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.content.ContextCompat
import com.smartwatercoaster.app.core.common.AppError

/**
 * Android 12+ (API 31+) 与旧版蓝牙权限及蓝牙开关状态辅助检查工具。
 */
object BlePermissionHelper {

    fun requiredPermissions(): List<String> {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            listOf(
                Manifest.permission.BLUETOOTH_SCAN,
                Manifest.permission.BLUETOOTH_CONNECT
            )
        } else {
            listOf(
                Manifest.permission.ACCESS_FINE_LOCATION
            )
        }
    }

    fun getMissingPermissions(context: Context): List<String> {
        return requiredPermissions().filter { permission ->
            ContextCompat.checkSelfPermission(context, permission) != PackageManager.PERMISSION_GRANTED
        }
    }

    fun hasAllPermissions(context: Context): Boolean {
        return getMissingPermissions(context).isEmpty()
    }

    fun isBluetoothSupported(context: Context): Boolean {
        val manager = context.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager
        return manager?.adapter != null
    }

    fun isBluetoothEnabled(context: Context): Boolean {
        val manager = context.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager
        val adapter = manager?.adapter ?: return false
        return try {
            adapter.isEnabled
        } catch (_: SecurityException) {
            false
        }
    }

    /**
     * 依次检查蓝牙硬件支持、蓝牙开关状态与运行时权限。
     * 若一切就绪返回 null，否则返回对应的 [AppError]。
     */
    fun checkBluetoothReady(context: Context): AppError? {
        if (!isBluetoothSupported(context)) {
            return AppError.BluetoothUnavailable()
        }
        val missing = getMissingPermissions(context)
        if (missing.isNotEmpty()) {
            return AppError.PermissionDenied(missingPermissions = missing)
        }
        if (!isBluetoothEnabled(context)) {
            return AppError.BluetoothDisabled()
        }
        return null
    }
}
