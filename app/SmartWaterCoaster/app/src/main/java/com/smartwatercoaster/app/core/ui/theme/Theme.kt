package com.smartwatercoaster.app.core.ui.theme

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

val CoasterBluePrimary = Color(0xFF4C7CF6)
val CoasterBlueLight = Color(0xFF6A94FF)
val CoasterBlueContainer = Color(0xFFE7EFFD)
val CoasterSurfaceWhite = Color(0xFFFFFFFF)
val CoasterSurfaceCard = Color(0xFFFDFEFF)
val CoasterBackgroundTop = Color(0xFFE9F1FF)
val CoasterBackgroundBottom = Color(0xFFF6F9FF)
val CoasterCardBorder = Color(0xFFE1EAFA)
val CoasterTextPrimary = Color(0xFF1D2744)
val CoasterTextSecondary = Color(0xFF6B7894)
val CoasterSuccessGreen = Color(0xFF1E9E6A)
val CoasterSuccessContainer = Color(0xFFE6F7EF)
val CoasterErrorRed = Color(0xFFE04848)
val CoasterErrorContainer = Color(0xFFFDECEC)
val CoasterWarningAmber = Color(0xFFD9820B)
val CoasterWarningContainer = Color(0xFFFFF5E5)

private val LightColorScheme = lightColorScheme(
    primary = CoasterBluePrimary,
    onPrimary = Color.White,
    primaryContainer = CoasterBlueContainer,
    onPrimaryContainer = CoasterBluePrimary,
    secondary = CoasterBlueLight,
    onSecondary = Color.White,
    background = CoasterBackgroundBottom,
    onBackground = CoasterTextPrimary,
    surface = CoasterSurfaceWhite,
    onSurface = CoasterTextPrimary,
    surfaceVariant = Color(0xFFF0F4FC),
    onSurfaceVariant = CoasterTextSecondary,
    outline = CoasterCardBorder,
    error = CoasterErrorRed,
    onError = Color.White,
    errorContainer = CoasterErrorContainer,
    onErrorContainer = CoasterErrorRed
)

private val CoasterTypography = Typography(
    headlineLarge = TextStyle(
        fontWeight = FontWeight.Bold,
        fontSize = 28.sp,
        lineHeight = 36.sp,
        color = CoasterTextPrimary
    ),
    headlineMedium = TextStyle(
        fontWeight = FontWeight.Bold,
        fontSize = 24.sp,
        lineHeight = 32.sp,
        color = CoasterTextPrimary
    ),
    titleLarge = TextStyle(
        fontWeight = FontWeight.SemiBold,
        fontSize = 18.sp,
        lineHeight = 26.sp,
        color = CoasterTextPrimary
    ),
    titleMedium = TextStyle(
        fontWeight = FontWeight.SemiBold,
        fontSize = 16.sp,
        lineHeight = 24.sp,
        color = CoasterTextPrimary
    ),
    bodyLarge = TextStyle(
        fontWeight = FontWeight.Normal,
        fontSize = 15.sp,
        lineHeight = 22.sp,
        color = CoasterTextPrimary
    ),
    bodyMedium = TextStyle(
        fontWeight = FontWeight.Normal,
        fontSize = 14.sp,
        lineHeight = 20.sp,
        color = CoasterTextSecondary
    ),
    labelLarge = TextStyle(
        fontWeight = FontWeight.Medium,
        fontSize = 14.sp,
        lineHeight = 20.sp
    ),
    labelMedium = TextStyle(
        fontWeight = FontWeight.Medium,
        fontSize = 12.sp,
        lineHeight = 16.sp
    )
)

@Composable
fun SmartWaterCoasterTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = LightColorScheme,
        typography = CoasterTypography,
        content = content
    )
}

@Composable
fun CoasterGradientBackground(
    modifier: Modifier = Modifier,
    content: @Composable BoxScope.() -> Unit
) {
    Box(
        modifier = modifier
            .fillMaxSize()
            .background(
                Brush.verticalGradient(
                    colors = listOf(
                        CoasterBackgroundTop,
                        CoasterBackgroundBottom,
                        Color(0xFFEEF4FF)
                    )
                )
            ),
        content = content
    )
}
