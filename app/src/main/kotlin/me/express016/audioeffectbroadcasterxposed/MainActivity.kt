package me.express016.audioeffectbroadcasterxposed

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.annotation.Keep
import me.express016.audioeffectbroadcasterxposed.data.local.AppSettingsManagerImpl
import me.express016.audioeffectbroadcasterxposed.di.HomeVMFactory
import me.express016.audioeffectbroadcasterxposed.ui.screens.home.HomeScreen
import me.express016.audioeffectbroadcasterxposed.ui.screens.home.HomeViewModel
import me.express016.audioeffectbroadcasterxposed.ui.theme.AudioEffectBroadcasterTheme

class MainActivity : ComponentActivity() {

    private val prefs by lazy {
        getSharedPreferences(PREFS, MODE_PRIVATE)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()

        val viewModel by viewModels<HomeViewModel> {
            HomeVMFactory(AppSettingsManagerImpl(prefs), applicationContext)
        }

        setContent {
            AudioEffectBroadcasterTheme {
                HomeScreen(viewModel = viewModel, isModuleActive = ::isModuleActive)
            }
        }
    }

    @Keep
    fun isModuleActive() = false
}
