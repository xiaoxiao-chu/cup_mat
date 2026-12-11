package com.smartwatercoaster.app.core.model

data class ReminderConfig(
    val intervalMinutes: Int,
    val volume: Int = 80,
    val brightness: Int = 60,
    val lightMode: Int = 2,
    val nightEnabled: Boolean = true,
    val city: String = "武汉"
)

/** 安全约束：覆写 toString 禁止暴露明文密码 */
data class WifiProvisionRequest(
    val ssid: String,
    val password: String
) {
    override fun toString(): String = "WifiProvisionRequest(ssid='$ssid', password='***')"
}

sealed interface WifiProvisionState {
    data object Idle : WifiProvisionState
    data object Sending : WifiProvisionState
    data object Accepted : WifiProvisionState
    data object Connecting : WifiProvisionState
    data class Connected(val ipAddress: String? = null) : WifiProvisionState
    data class Saved(val ssid: String) : WifiProvisionState
    data class Failed(val reason: String, val errorCode: Int? = null) : WifiProvisionState
}
