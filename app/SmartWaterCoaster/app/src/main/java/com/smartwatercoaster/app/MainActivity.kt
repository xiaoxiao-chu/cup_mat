package com.smartwatercoaster.app

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavGraph.Companion.findStartDestination
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.currentBackStackEntryAsState
import androidx.navigation.compose.rememberNavController
import com.smartwatercoaster.app.core.di.AppContainer
import com.smartwatercoaster.app.core.navigation.AppDestination
import com.smartwatercoaster.app.core.ui.theme.CoasterBlueContainer
import com.smartwatercoaster.app.core.ui.theme.CoasterBluePrimary
import com.smartwatercoaster.app.core.ui.theme.CoasterGradientBackground
import com.smartwatercoaster.app.core.ui.theme.CoasterTextSecondary
import com.smartwatercoaster.app.core.ui.theme.SmartWaterCoasterTheme
import com.smartwatercoaster.app.feature.device.DeviceScreen
import com.smartwatercoaster.app.feature.device.DeviceViewModel
import com.smartwatercoaster.app.feature.resources.ResourceScreen
import com.smartwatercoaster.app.feature.resources.ResourceViewModel
import com.smartwatercoaster.app.feature.settings.SettingsScreen
import com.smartwatercoaster.app.feature.settings.SettingsViewModel
import com.smartwatercoaster.app.feature.wifi.WifiScreen
import com.smartwatercoaster.app.feature.wifi.WifiViewModel

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val container = (application as SmartWaterCoasterApp).container
        setContent {
            SmartWaterCoasterTheme {
                SmartWaterCoasterRoot(container = container)
            }
        }
    }
}

@Composable
fun SmartWaterCoasterRoot(container: AppContainer) {
    val navController = rememberNavController()
    val backStackEntry by navController.currentBackStackEntryAsState()
    val currentRoute = backStackEntry?.destination?.route

    val deviceViewModel: DeviceViewModel = viewModel(factory = DeviceViewModel.factory(container))
    val settingsViewModel: SettingsViewModel = viewModel(factory = SettingsViewModel.factory(container))
    val wifiViewModel: WifiViewModel = viewModel(factory = WifiViewModel.factory(container))
    val resourceViewModel: ResourceViewModel = viewModel(factory = ResourceViewModel.factory(container))

    val navigateToTab: (AppDestination) -> Unit = { destination ->
        navController.navigate(destination.route) {
            popUpTo(navController.graph.findStartDestination().id) {
                saveState = true
            }
            launchSingleTop = true
            restoreState = true
        }
    }

    CoasterGradientBackground {
        Scaffold(
            containerColor = Color.Transparent,
            bottomBar = {
                NavigationBar(
                    containerColor = Color.White.copy(alpha = 0.96f),
                    tonalElevation = 4.dp
                ) {
                    AppDestination.entries.forEach { destination ->
                        val selected = currentRoute == destination.route
                        NavigationBarItem(
                            selected = selected,
                            onClick = { navigateToTab(destination) },
                            icon = {
                                Icon(
                                    imageVector = if (selected) destination.selectedIcon else destination.unselectedIcon,
                                    contentDescription = destination.label
                                )
                            },
                            label = { Text(destination.label) },
                            colors = NavigationBarItemDefaults.colors(
                                selectedIconColor = CoasterBluePrimary,
                                selectedTextColor = CoasterBluePrimary,
                                unselectedIconColor = CoasterTextSecondary,
                                unselectedTextColor = CoasterTextSecondary,
                                indicatorColor = CoasterBlueContainer
                            )
                        )
                    }
                }
            }
        ) { innerPadding ->
            NavHost(
                navController = navController,
                startDestination = AppDestination.DEVICE.route,
                modifier = Modifier.padding(innerPadding)
            ) {
                composable(AppDestination.DEVICE.route) {
                    DeviceScreen(viewModel = deviceViewModel)
                }
                composable(AppDestination.SETTINGS.route) {
                    SettingsScreen(
                        viewModel = settingsViewModel,
                        onGoToDevice = { navigateToTab(AppDestination.DEVICE) }
                    )
                }
                composable(AppDestination.WIFI.route) {
                    WifiScreen(
                        viewModel = wifiViewModel,
                        onGoToDevice = { navigateToTab(AppDestination.DEVICE) }
                    )
                }
                composable(AppDestination.RESOURCES.route) {
                    ResourceScreen(
                        viewModel = resourceViewModel,
                        onGoToDevice = { navigateToTab(AppDestination.DEVICE) }
                    )
                }
            }
        }
    }
}
