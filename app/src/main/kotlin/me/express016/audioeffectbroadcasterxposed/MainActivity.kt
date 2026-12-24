package me.express016.audioeffectbroadcasterxposed

import android.content.Context
import android.content.SharedPreferences
import android.graphics.Color
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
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
        getSharedPreferences(PREFS, Context.MODE_PRIVATE)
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
                    HomeScreen(viewModel = viewModel)
                }
            }
        }
    }
}
