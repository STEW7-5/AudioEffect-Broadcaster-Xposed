package me.express016.audioeffectbroadcasterxposed.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

private val VoiceForgeDarkScheme = darkColorScheme(
    primary = VfCyan,
    onPrimary = Color(0xFF002026),
    primaryContainer = VfCyanDim,
    onPrimaryContainer = VfTextPrimary,
    secondary = VfViolet,
    onSecondary = Color.White,
    secondaryContainer = VfSurfaceHigh,
    onSecondaryContainer = VfTextPrimary,
    tertiary = VfEmerald,
    onTertiary = Color(0xFF002112),
    background = VfVoid,
    onBackground = VfTextPrimary,
    surface = VfSurface,
    onSurface = VfTextPrimary,
    surfaceVariant = VfSurfaceHigh,
    onSurfaceVariant = VfTextSecondary,
    outline = VfBorder,
    error = VfCrimson,
    onError = Color.White,
    errorContainer = Color(0xFF3E1418),
    onErrorContainer = Color(0xFFFFB4AB)
)

@Composable
fun AudioEffectBroadcasterTheme(
    content: @Composable () -> Unit
) {
    MaterialTheme(
        colorScheme = VoiceForgeDarkScheme,
        typography = Typography,
        content = content
    )
}
