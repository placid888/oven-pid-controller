package com.ovenpid.app

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.ui.graphics.Color
import androidx.lifecycle.viewmodel.compose.viewModel
import com.ovenpid.app.ui.OvenAppScreen
import com.ovenpid.app.ui.OvenViewModel

private val OvenDarkColors = darkColorScheme(
    primary = Color(0xFF00E1FF),
    secondary = Color(0xFFFFB928),
    background = Color(0xFF080D16),
    surface = Color(0xFF121C2C),
    onPrimary = Color.Black,
    onBackground = Color(0xFFF0F8FF),
    onSurface = Color(0xFFF0F8FF)
)

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            MaterialTheme(colorScheme = OvenDarkColors) {
                val vm: OvenViewModel = viewModel()
                OvenAppScreen(vm = vm)
            }
        }
    }
}
