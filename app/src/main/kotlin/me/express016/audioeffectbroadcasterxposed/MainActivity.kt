package me.express016.audioeffectbroadcasterxposed

import android.annotation.SuppressLint
import android.content.Context
import android.content.SharedPreferences
import android.graphics.Color
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.annotation.Keep
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.LayoutDirection
import me.express016.audioeffectbroadcasterxposed.data.local.AppSettingsManagerImpl
import me.express016.audioeffectbroadcasterxposed.di.HomeVMFactory
import me.express016.audioeffectbroadcasterxposed.ui.screens.home.HomeScreen
import me.express016.audioeffectbroadcasterxposed.ui.screens.home.HomeViewModel
import me.express016.audioeffectbroadcasterxposed.ui.theme.AudioEffectBroadcasterTheme

class MainActivity : ComponentActivity() {

    private val prefs: SharedPreferences by lazy {
        openModulePrefs(this)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(Color.TRANSPARENT)
        )

        val viewModel by viewModels<HomeViewModel> {
            HomeVMFactory(AppSettingsManagerImpl(prefs), applicationContext)
        }

        setContent {
            AudioEffectBroadcasterTheme {
                CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Rtl) {
                    HomeScreen(viewModel = viewModel, isModuleActive = ::isModuleActive)
                }
            }
        }
    }

    @Keep
    fun isModuleActive() = false

    companion object {
        /**
         * Official LSPosed "New XSharedPreferences" pattern (Android 8..16):
         * Uses MODE_WORLD_READABLE so LSPosed hooks ContextImpl.getPreferencesDir()
         * and exposes prefs safely to hooked target apps across Android 11-16 sandboxes.
         * Falls back to MODE_PRIVATE if module is not yet active in LSPosed.
         */
        @Suppress("DEPRECATION")
        @SuppressLint("WorldReadableFiles")
        fun openModulePrefs(context: Context): SharedPreferences {
            return try {
                context.getSharedPreferences(PREFS, Context.MODE_WORLD_READABLE)
            } catch (_: SecurityException) {
                context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
            }
        }
    }
}
