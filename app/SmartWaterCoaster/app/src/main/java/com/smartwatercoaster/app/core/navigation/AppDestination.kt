package com.smartwatercoaster.app.core.navigation

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Devices
import androidx.compose.material.icons.outlined.Layers
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.Wifi
import androidx.compose.material.icons.rounded.Devices
import androidx.compose.material.icons.rounded.Layers
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.ui.graphics.vector.ImageVector

enum class AppDestination(
    val route: String,
    val label: String,
    val selectedIcon: ImageVector,
    val unselectedIcon: ImageVector
) {
    DEVICE(
        route = "device",
        label = "设备",
        selectedIcon = Icons.Rounded.Devices,
        unselectedIcon = Icons.Outlined.Devices
    ),
    SETTINGS(
        route = "settings",
        label = "设置",
        selectedIcon = Icons.Rounded.Settings,
        unselectedIcon = Icons.Outlined.Settings
    ),
    WIFI(
        route = "wifi",
        label = "配网",
        selectedIcon = Icons.Rounded.Wifi,
        unselectedIcon = Icons.Outlined.Wifi
    ),
    RESOURCES(
        route = "resources",
        label = "资源",
        selectedIcon = Icons.Rounded.Layers,
        unselectedIcon = Icons.Outlined.Layers
    )
}
