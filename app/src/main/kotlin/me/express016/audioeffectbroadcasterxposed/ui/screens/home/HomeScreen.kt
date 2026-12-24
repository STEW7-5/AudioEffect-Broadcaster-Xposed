package me.express016.audioeffectbroadcasterxposed.ui.screens.home

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.BottomSheetDefaults
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.vectorResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import me.express016.audioeffectbroadcasterxposed.BuildConfig
import me.express016.audioeffectbroadcasterxposed.R
import me.express016.audioeffectbroadcasterxposed.data.ipc.ZygiskStatus
import me.express016.audioeffectbroadcasterxposed.model.PresetCategory
import me.express016.audioeffectbroadcasterxposed.model.SheetType
import me.express016.audioeffectbroadcasterxposed.model.VoiceConfig
import me.express016.audioeffectbroadcasterxposed.model.VoicePreset
import me.express016.audioeffectbroadcasterxposed.ui.bottomsheets.AppsSheetContent
import me.express016.audioeffectbroadcasterxposed.ui.bottomsheets.MicAppsSheetContent
import me.express016.audioeffectbroadcasterxposed.ui.bottomsheets.MiscellaneousSheetContent
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfAmber
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfBorder
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfCrimson
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfCyan
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfEmerald
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfSurface
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfSurfaceHigh
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfTextMuted
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfTextPrimary
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfTextSecondary
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfViolet
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfVoid
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.sin

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun HomeScreen(
    viewModel: HomeViewModel,
    isModuleActive: () -> Boolean
) {
    val context = LocalContext.current
    val config by viewModel.voiceConfig.collectAsStateWithLifecycle()
    val zygiskStatus by viewModel.zygiskStatus.collectAsStateWithLifecycle()
    val micTargetApps by viewModel.micTargetApps.collectAsStateWithLifecycle()
    val allAppsMic by viewModel.allAppsMic.collectAsStateWithLifecycle()
    val syncMessage by viewModel.syncMessage.collectAsStateWithLifecycle()
    val isPreviewRunning by viewModel.isPreviewRunning.collectAsStateWithLifecycle()
    val previewLevel by viewModel.previewLevel.collectAsStateWithLifecycle()
    val previewError by viewModel.previewError.collectAsStateWithLifecycle()

    var showAdvancedFx by remember { mutableStateOf(false) }
    var selectedCategory by remember { mutableStateOf(PresetCategory.ALL) }
    var micPermissionDenied by remember { mutableStateOf(false) }

    val lifecycleOwner = LocalLifecycleOwner.current
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            // Release hardware microphone immediately when switching to Google Meet / WhatsApp!
            if (event == Lifecycle.Event.ON_STOP) {
                viewModel.stopPreview()
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }

    LaunchedEffect(previewError) {
        previewError?.let {
            viewModel.showInfoMessage(it)
            viewModel.clearPreviewError()
        }
    }

    val micPermLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestPermission()
    ) { granted ->
        if (granted) {
            micPermissionDenied = false
            viewModel.togglePreview()
        } else {
            micPermissionDenied = true
            viewModel.showInfoMessage("يلزم منح إذن الميكروفون لتجربة صوتك مباشرة")
        }
    }

    val lsposedActive = isModuleActive()

    Scaffold(
        containerColor = VfVoid
    ) { innerPadding ->
        LazyColumn(
            modifier = Modifier
                .fillMaxSize()
                .background(
                    Brush.verticalGradient(
                        colors = listOf(
                            Color(0xFF0B1120),
                            VfVoid,
                            Color(0xFF06080D)
                        )
                    )
                )
                .padding(innerPadding),
            contentPadding = PaddingValues(horizontal = 14.dp, vertical = 12.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            // 1. Studio Header
            item {
                StudioHeader(
                    version = BuildConfig.VERSION_NAME,
                    onSyncClick = { viewModel.refreshZygiskStatus() }
                )
            }

            // Transient sync banner
            item {
                AnimatedVisibility(visible = syncMessage != null) {
                    Surface(
                        modifier = Modifier.fillMaxWidth(),
                        shape = RoundedCornerShape(12.dp),
                        color = VfCyan.copy(alpha = 0.14f),
                        border = BorderStroke(1.dp, VfCyan.copy(alpha = 0.5f))
                    ) {
                        Text(
                            text = syncMessage.orEmpty(),
                            modifier = Modifier.padding(horizontal = 14.dp, vertical = 10.dp),
                            color = VfCyan,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.Medium
                        )
                    }
                }
            }

            // Permission denied quick recovery banner
            item {
                AnimatedVisibility(visible = micPermissionDenied) {
                    Surface(
                        modifier = Modifier.fillMaxWidth(),
                        shape = RoundedCornerShape(12.dp),
                        color = VfCrimson.copy(alpha = 0.14f),
                        border = BorderStroke(1.dp, VfCrimson.copy(alpha = 0.5f))
                    ) {
                        Row(
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Text(
                                text = "إذن الميكروفون مرفوض للمعاينة",
                                color = VfTextPrimary,
                                fontSize = 12.sp,
                                modifier = Modifier.weight(1f)
                            )
                            OutlinedButton(
                                onClick = {
                                    context.startActivity(
                                        Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS).apply {
                                            data = Uri.fromParts("package", context.packageName, null)
                                        }
                                    )
                                },
                                shape = RoundedCornerShape(10.dp),
                                border = BorderStroke(1.dp, VfCrimson)
                            ) {
                                Text("الإعدادات", color = VfCrimson, fontSize = 11.sp)
                            }
                        }
                    }
                }
            }

            // 2. Dual-layer Status Badges (LSPosed + Zygisk Native + Zero-Leak)
            item {
                DualLayerStatusBar(
                    lsposedActive = lsposedActive,
                    zygiskStatus = zygiskStatus,
                    zeroLeak = config.zeroLeak
                )
            }

            // 3. Master Control Deck + Live Waveform Visualizer + Panic Mute
            item {
                MasterControlDeck(
                    config = config,
                    isPreviewRunning = isPreviewRunning,
                    previewLevel = previewLevel,
                    onToggleMaster = { viewModel.toggleMasterEnabled() },
                    onToggleMute = { viewModel.toggleMuteMic() },
                    onTogglePreview = {
                        val granted = ContextCompat.checkSelfPermission(
                            context, Manifest.permission.RECORD_AUDIO
                        ) == PackageManager.PERMISSION_GRANTED
                        if (granted || isPreviewRunning) {
                            viewModel.togglePreview()
                        } else {
                            micPermLauncher.launch(Manifest.permission.RECORD_AUDIO)
                        }
                    }
                )
            }

            // 4. Target Apps Quick Card (Google Meet, WhatsApp, Discord, etc.)
            item {
                TargetAppsBanner(
                    count = micTargetApps.size,
                    allApps = allAppsMic,
                    onClick = { viewModel.openSheet(SheetType.MIC_TARGET_APPS) }
                )
            }

            // 5. Voice Presets Categories + 19 Ready-to-Use Studio Presets Grid
            item {
                SectionHeader(
                    title = "قوائم الأصوات الجاهزة (19 نمطاً)",
                    trailing = config.preset.nameAr,
                    trailingColor = Color(config.preset.accentHex)
                )
                Spacer(modifier = Modifier.height(6.dp))
                Text(
                    text = config.preset.shortDesc,
                    color = VfTextSecondary,
                    fontSize = 12.sp
                )
                Spacer(modifier = Modifier.height(8.dp))
                PresetCategoryChips(
                    selected = selectedCategory,
                    onSelect = { selectedCategory = it }
                )
                Spacer(modifier = Modifier.height(10.dp))
                VoicePresetsGrid(
                    category = selectedCategory,
                    selected = config.preset,
                    onSelect = { viewModel.selectPreset(it) }
                )
            }

            // 5.5 Dedicated Vocal Polish & Natural Lift System (ترفيع ناعم + فلترة النبحة والشخيخ)
            item {
                VocalPolishCard(
                    config = config,
                    onTogglePolish = { viewModel.toggleVocalPolish() },
                    onSoftLiftChange = { v -> viewModel.updateVoiceParam { it.copy(softLiftAmount = v) } },
                    onDeRaspChange = { v -> viewModel.updateVoiceParam { it.copy(deRaspAmount = v) } },
                    onDeEssChange = { v -> viewModel.updateVoiceParam { it.copy(deEssAmount = v) } },
                    onHissCutChange = { v -> viewModel.updateVoiceParam { it.copy(hissCutAmount = v) } }
                )
            }

            // 6. Pitch & Formant Rack
            item {
                PitchFormantCard(
                    config = config,
                    onPitchChange = { v -> viewModel.updateVoiceParam { it.copy(pitchSemitones = v) } },
                    onFormantChange = { v -> viewModel.updateVoiceParam { it.copy(formantShift = v) } },
                    onGainChange = { v -> viewModel.updateVoiceParam { it.copy(gainDb = v) } },
                    onReset = { viewModel.resetCustomParameters() }
                )
            }

            // 7. 5-Band Parametric EQ
            item {
                EqRackCard(
                    bands = config.eqBandsDb,
                    onBandChange = { idx, db -> viewModel.updateEqBand(idx, db) }
                )
            }

            // 8. Advanced FX & Filters (Robot, Echo, Chorus, Drive, Bitcrush, Bandpass, Whisper, Sub-Octave)
            item {
                AdvancedFxCard(
                    expanded = showAdvancedFx,
                    config = config,
                    onToggleExpand = { showAdvancedFx = !showAdvancedFx },
                    onUpdate = { viewModel.updateVoiceParam(it) }
                )
            }

            // 9. Zero-Leak Security Guard Card
            item {
                ZeroLeakGuardCard(
                    config = config,
                    onToggleZeroLeak = { viewModel.toggleZeroLeak() },
                    onToggleBlockMr = { viewModel.toggleBlockMediaRecorder() }
                )
            }

            // 10. Original Broadcaster Tools (ExoPlayer / AudioTrack -> Wavelet / ViPER)
            item {
                SectionHeader(
                    title = "بث المؤثرات (Playback Broadcaster)",
                    trailing = "EQ Companion",
                    trailingColor = VfTextMuted
                )
                Spacer(modifier = Modifier.height(8.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    CompactActionCard(
                        modifier = Modifier.weight(1f),
                        title = "تطبيقات AudioTrack",
                        subtitle = "إجبار البث",
                        iconRes = R.drawable.outline_android_24,
                        accent = VfCyan,
                        onClick = { viewModel.openSheet(SheetType.FORCED_AUDIOTRACK_APPS) }
                    )
                    CompactActionCard(
                        modifier = Modifier.weight(1f),
                        title = "إعدادات الهوك",
                        subtitle = "التأخير والوضع",
                        iconRes = R.drawable.outline_settings_24,
                        accent = VfViolet,
                        onClick = { viewModel.openSheet(SheetType.MISCELLANEOUS) }
                    )
                }
            }

            item { Spacer(modifier = Modifier.height(20.dp)) }
        }

        if (viewModel.currentSheet != SheetType.NONE) {
            val modalSheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
            ModalBottomSheet(
                onDismissRequest = { viewModel.dismissSheet() },
                sheetState = modalSheetState,
                containerColor = VfSurface,
                dragHandle = { BottomSheetDefaults.DragHandle(width = 56.dp, color = VfBorder) }
            ) {
                when (viewModel.currentSheet) {
                    SheetType.MIC_TARGET_APPS -> MicAppsSheetContent(viewModel)
                    SheetType.FORCED_AUDIOTRACK_APPS -> AppsSheetContent(viewModel)
                    SheetType.MISCELLANEOUS -> MiscellaneousSheetContent(viewModel)
                    else -> Unit
                }
            }
        }
    }
}

@Composable
private fun StudioHeader(version: String, onSyncClick: () -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Column {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Box(
                    modifier = Modifier
                        .size(10.dp)
                        .clip(CircleShape)
                        .background(VfCyan)
                )
                Spacer(modifier = Modifier.width(8.dp))
                Text(
                    text = "VoiceForge Studio",
                    color = VfTextPrimary,
                    fontSize = 23.sp,
                    fontWeight = FontWeight.ExtraBold,
                    letterSpacing = (-0.5).sp
                )
                Spacer(modifier = Modifier.width(8.dp))
                Surface(
                    shape = RoundedCornerShape(6.dp),
                    color = VfViolet.copy(alpha = 0.2f),
                    border = BorderStroke(1.dp, VfViolet.copy(alpha = 0.5f))
                ) {
                    Text(
                        text = "v$version",
                        modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp),
                        color = VfViolet,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.Bold
                    )
                }
            }
            Text(
                text = "LSPosed Java + Zygisk Native • Zero-Leak Mic DSP",
                color = VfTextSecondary,
                fontSize = 12.sp
            )
        }

        Surface(
            shape = CircleShape,
            color = VfSurfaceHigh,
            border = BorderStroke(1.dp, VfBorder)
        ) {
            IconButton(onClick = onSyncClick) {
                Icon(
                    imageVector = ImageVector.vectorResource(R.drawable.outline_refresh_24),
                    contentDescription = "مزامنة",
                    tint = VfCyan
                )
            }
        }
    }
}

@Composable
private fun DualLayerStatusBar(
    lsposedActive: Boolean,
    zygiskStatus: ZygiskStatus,
    zeroLeak: Boolean
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        StatusPill(
            modifier = Modifier.weight(1f),
            label = "LSPosed",
            value = if (lsposedActive) "نشط" else "غير مفعل",
            color = if (lsposedActive) VfEmerald else VfAmber
        )
        StatusPill(
            modifier = Modifier.weight(1f),
            label = "Zygisk",
            value = when {
                zygiskStatus.moduleInstalled -> zygiskStatus.moduleVersion
                zygiskStatus.hasRoot -> "غير مثبت"
                else -> "بانتظار Root"
            },
            color = if (zygiskStatus.moduleInstalled) VfViolet else VfAmber
        )
        StatusPill(
            modifier = Modifier.weight(1f),
            label = "Zero-Leak",
            value = if (zeroLeak) "محمي" else "موقوف",
            color = if (zeroLeak) VfCyan else VfCrimson
        )
    }
}

@Composable
private fun StatusPill(
    modifier: Modifier,
    label: String,
    value: String,
    color: Color
) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(14.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, color.copy(alpha = 0.35f))
    ) {
        Column(modifier = Modifier.padding(horizontal = 10.dp, vertical = 9.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Box(
                    modifier = Modifier
                        .size(7.dp)
                        .clip(CircleShape)
                        .background(color)
                )
                Spacer(modifier = Modifier.width(6.dp))
                Text(
                    text = label,
                    color = VfTextMuted,
                    fontSize = 10.sp,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1
                )
            }
            Spacer(modifier = Modifier.height(3.dp))
            Text(
                text = value,
                color = color,
                fontSize = 12.sp,
                fontWeight = FontWeight.Bold,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@Composable
private fun MasterControlDeck(
    config: VoiceConfig,
    isPreviewRunning: Boolean,
    previewLevel: Float,
    onToggleMaster: () -> Unit,
    onToggleMute: () -> Unit,
    onTogglePreview: () -> Unit
) {
    val accentColor by animateColorAsState(
        targetValue = when {
            config.muteMic -> VfCrimson
            config.enabled -> Color(config.preset.accentHex)
            else -> VfBorder
        },
        label = "deckAccent"
    )

    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(22.dp),
        color = VfSurface,
        border = BorderStroke(1.2.dp, accentColor.copy(alpha = if (config.enabled || config.muteMic) 0.7f else 1f))
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .background(
                    Brush.linearGradient(
                        colors = listOf(
                            accentColor.copy(alpha = 0.14f),
                            Color.Transparent
                        )
                    )
                )
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = when {
                            config.muteMic -> "الميكروفون مكتوم فوراً"
                            config.enabled -> "مغير الصوت نشط • ${config.preset.nameAr}"
                            else -> "مغير الصوت متوقف"
                        },
                        color = VfTextPrimary,
                        fontWeight = FontWeight.Bold,
                        fontSize = 16.sp
                    )
                    Text(
                        text = if (config.enabled)
                            "التعديل الفوري يعمل على كل الجلسات المستهدفة"
                        else
                            "اضغط تشغيل لبدء تغيير الترددات والنبرة",
                        color = VfTextSecondary,
                        fontSize = 12.sp
                    )
                }

                Switch(
                    checked = config.enabled,
                    onCheckedChange = { onToggleMaster() },
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = VfVoid,
                        checkedTrackColor = VfCyan,
                        uncheckedTrackColor = VfSurfaceHigh
                    )
                )
            }

            // Real-time Animated Waveform Display
            LiveWaveformMeter(
                active = config.enabled || isPreviewRunning,
                level = if (isPreviewRunning) previewLevel else if (config.enabled) 0.28f else 0.04f,
                muted = config.muteMic,
                color = if (config.muteMic) VfCrimson else Color(config.preset.accentHex)
            )

            // Panic Mute + Live Mic Audition buttons
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Button(
                    onClick = onToggleMute,
                    modifier = Modifier.weight(1f),
                    shape = RoundedCornerShape(14.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (config.muteMic) VfCrimson else VfSurfaceHigh,
                        contentColor = if (config.muteMic) Color.White else VfCrimson
                    ),
                    border = BorderStroke(1.dp, VfCrimson.copy(alpha = 0.55f))
                ) {
                    Text(
                        text = if (config.muteMic) "إلغاء الكتم" else "كتم طارئ",
                        fontWeight = FontWeight.Bold,
                        fontSize = 13.sp
                    )
                }

                OutlinedButton(
                    onClick = onTogglePreview,
                    modifier = Modifier.weight(1f),
                    shape = RoundedCornerShape(14.dp),
                    border = BorderStroke(1.dp, if (isPreviewRunning) VfEmerald else VfCyan),
                    colors = ButtonDefaults.outlinedButtonColors(
                        containerColor = if (isPreviewRunning) VfEmerald.copy(alpha = 0.16f) else Color.Transparent,
                        contentColor = if (isPreviewRunning) VfEmerald else VfCyan
                    )
                ) {
                    Text(
                        text = if (isPreviewRunning) "إيقاف التجربة" else "جرّب صوتك الآن",
                        fontWeight = FontWeight.Bold,
                        fontSize = 13.sp
                    )
                }
            }
        }
    }
}

@Composable
private fun LiveWaveformMeter(
    active: Boolean,
    level: Float,
    muted: Boolean,
    color: Color
) {
    val phase = if (active && !muted) {
        val infinite = rememberInfiniteTransition(label = "wave")
        infinite.animateFloat(
            initialValue = 0f,
            targetValue = 6.28318f,
            animationSpec = infiniteRepeatable(
                animation = tween(durationMillis = 1500, easing = LinearEasing),
                repeatMode = RepeatMode.Restart
            ),
            label = "phase"
        ).value
    } else {
        0f
    }

    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(50.dp)
            .clip(RoundedCornerShape(12.dp))
            .background(Color(0xFF070A12))
    ) {
        val barCount = 34
        val gap = 4.dp.toPx()
        val barWidth = (size.width - gap * (barCount - 1) - 16.dp.toPx()) / barCount
        val centerY = size.height / 2f

        for (i in 0 until barCount) {
            val norm = i.toFloat() / barCount
            val wave = if (muted || !active) {
                0.08f
            } else {
                val env = sin(norm * Math.PI).toFloat()
                val ripple = abs(sin(norm * 10f + phase)).coerceIn(0.15f, 1f)
                (0.12f + ripple * env * (0.45f + level * 1.9f)).coerceIn(0.08f, 0.94f)
            }
            val barH = size.height * wave
            val x = 8.dp.toPx() + i * (barWidth + gap)
            drawRoundRect(
                color = if (muted) VfCrimson.copy(alpha = 0.35f) else color.copy(alpha = 0.45f + 0.5f * wave),
                topLeft = Offset(x, centerY - barH / 2f),
                size = Size(barWidth, barH),
                cornerRadius = CornerRadius(barWidth / 2f, barWidth / 2f)
            )
        }
    }
}

@Composable
private fun TargetAppsBanner(
    count: Int,
    allApps: Boolean,
    onClick: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(16.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, VfBorder),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 14.dp, vertical = 14.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(40.dp)
                    .clip(RoundedCornerShape(12.dp))
                    .background(VfViolet.copy(alpha = 0.18f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = ImageVector.vectorResource(R.drawable.outline_android_24),
                    contentDescription = null,
                    tint = VfViolet,
                    modifier = Modifier.size(22.dp)
                )
            }
            Spacer(modifier = Modifier.width(12.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "التطبيقات المستهدفة (Meet, WhatsApp...)",
                    color = VfTextPrimary,
                    fontWeight = FontWeight.SemiBold,
                    fontSize = 14.sp
                )
                Text(
                    text = if (allApps) "الوضع العام: كل تطبيقات الميكروفون مفعلة"
                    else "محدد حالياً: $count تطبيق — اضغط للتعديل",
                    color = if (allApps) VfEmerald else VfTextSecondary,
                    fontSize = 12.sp
                )
            }
            Surface(
                shape = RoundedCornerShape(8.dp),
                color = VfSurfaceHigh
            ) {
                Text(
                    text = if (allApps) "الكل" else "$count",
                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
                    color = VfCyan,
                    fontWeight = FontWeight.Bold,
                    fontSize = 12.sp
                )
            }
        }
    }
}

@Composable
private fun SectionHeader(title: String, trailing: String, trailingColor: Color) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = title,
            color = VfTextPrimary,
            fontWeight = FontWeight.Bold,
            fontSize = 15.sp
        )
        Text(
            text = trailing,
            color = trailingColor,
            fontWeight = FontWeight.SemiBold,
            fontSize = 12.sp
        )
    }
}

@Composable
private fun PresetCategoryChips(
    selected: PresetCategory,
    onSelect: (PresetCategory) -> Unit
) {
    LazyRow(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        items(items = PresetCategory.entries, key = { it.name }) { cat ->
            val isActive = cat == selected
            Surface(
                modifier = Modifier
                    .clip(RoundedCornerShape(12.dp))
                    .clickable { onSelect(cat) },
                shape = RoundedCornerShape(12.dp),
                color = if (isActive) VfCyan.copy(alpha = 0.2f) else VfSurface,
                border = BorderStroke(
                    width = if (isActive) 1.2.dp else 1.dp,
                    color = if (isActive) VfCyan else VfBorder
                )
            ) {
                Text(
                    text = cat.titleAr,
                    modifier = Modifier.padding(vertical = 8.dp, horizontal = 14.dp),
                    color = if (isActive) VfCyan else VfTextSecondary,
                    fontSize = 12.sp,
                    fontWeight = if (isActive) FontWeight.Bold else FontWeight.Medium,
                    maxLines = 1
                )
            }
        }
    }
}

@Composable
private fun VoicePresetsGrid(
    category: PresetCategory,
    selected: VoicePreset,
    onSelect: (VoicePreset) -> Unit
) {
    val filtered = remember(category) {
        if (category == PresetCategory.ALL) VoicePreset.entries
        else VoicePreset.entries.filter { it.category == category || it == VoicePreset.CUSTOM }
    }
    val rows = remember(filtered) { filtered.chunked(3) }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        rows.forEach { rowPresets ->
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                rowPresets.forEach { preset ->
                    val isSelected = preset == selected
                    val accent = Color(preset.accentHex)
                    Surface(
                        modifier = Modifier
                            .weight(1f)
                            .clip(RoundedCornerShape(14.dp))
                            .clickable { onSelect(preset) },
                        shape = RoundedCornerShape(14.dp),
                        color = if (isSelected) accent.copy(alpha = 0.2f) else VfSurface,
                        border = BorderStroke(
                            width = if (isSelected) 1.5.dp else 1.dp,
                            color = if (isSelected) accent else VfBorder
                        )
                    ) {
                        Column(
                            modifier = Modifier.padding(horizontal = 8.dp, vertical = 10.dp),
                            verticalArrangement = Arrangement.spacedBy(3.dp)
                        ) {
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                Box(
                                    modifier = Modifier
                                        .size(7.dp)
                                        .clip(CircleShape)
                                        .background(accent)
                                )
                                Text(
                                    text = preset.tag,
                                    color = accent.copy(alpha = 0.9f),
                                    fontSize = 8.sp,
                                    fontWeight = FontWeight.Bold,
                                    maxLines = 1
                                )
                            }
                            Text(
                                text = preset.nameAr,
                                color = VfTextPrimary,
                                fontSize = 12.sp,
                                fontWeight = if (isSelected) FontWeight.Bold else FontWeight.Medium,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                            Text(
                                text = preset.nameEn,
                                color = VfTextMuted,
                                fontSize = 10.sp,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                    }
                }
                repeat(3 - rowPresets.size) {
                    Spacer(modifier = Modifier.weight(1f))
                }
            }
        }
    }
}

@Composable
private fun VocalPolishCard(
    config: VoiceConfig,
    onTogglePolish: () -> Unit,
    onSoftLiftChange: (Float) -> Unit,
    onDeRaspChange: (Float) -> Unit,
    onDeEssChange: (Float) -> Unit,
    onHissCutChange: (Float) -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.2.dp, VfEmerald.copy(alpha = if (config.vocalPolishEnabled) 0.55f else 0.18f))
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .background(
                    Brush.linearGradient(
                        colors = listOf(VfEmerald.copy(alpha = 0.08f), Color.Transparent)
                    )
                )
                .padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(modifier = Modifier.weight(1f).padding(end = 10.dp)) {
                    Text(
                        text = "منظومة الترفيع وتنقية الصوت",
                        color = VfTextPrimary,
                        fontWeight = FontWeight.Bold,
                        fontSize = 14.sp
                    )
                    Text(
                        text = "ترفيع ناعم + فلترة النبحة والخشونة + إزالة الشخيخ والصفير",
                        color = VfTextSecondary,
                        fontSize = 11.sp
                    )
                }
                Switch(
                    checked = config.vocalPolishEnabled,
                    onCheckedChange = { onTogglePolish() },
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = VfVoid,
                        checkedTrackColor = VfEmerald
                    )
                )
            }

            HorizontalDivider(color = VfBorder)

            StudioSlider(
                label = "ترفيع صوت ناعم وطبيعي (Soft Lift)",
                valueText = "+${formatSigned(config.softLiftAmount * 3.5f).removePrefix("+")} st",
                value = config.softLiftAmount,
                range = 0f..1f,
                accent = VfCyan,
                onValueChange = onSoftLiftChange
            )
            StudioSlider(
                label = "فلترة النبحة والخشونة (De-Rasp)",
                valueText = "${(config.deRaspAmount * 100).roundToInt()}%",
                value = config.deRaspAmount,
                range = 0f..1f,
                accent = VfEmerald,
                onValueChange = onDeRaspChange
            )
            StudioSlider(
                label = "إزالة الشخيخ والصفير (De-Esser)",
                valueText = "${(config.deEssAmount * 100).roundToInt()}%",
                value = config.deEssAmount,
                range = 0f..1f,
                accent = VfViolet,
                onValueChange = onDeEssChange
            )
            StudioSlider(
                label = "تنعيم الهسيس الرقمي (Hiss Cut)",
                valueText = "${(config.hissCutAmount * 100).roundToInt()}%",
                value = config.hissCutAmount,
                range = 0f..1f,
                accent = VfAmber,
                onValueChange = onHissCutChange
            )
        }
    }
}

@Composable
private fun PitchFormantCard(
    config: VoiceConfig,
    onPitchChange: (Float) -> Unit,
    onFormantChange: (Float) -> Unit,
    onGainChange: (Float) -> Unit,
    onReset: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, VfBorder)
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = "طبقة الصوت والنبرة (Pitch & Formant)",
                    color = VfTextPrimary,
                    fontWeight = FontWeight.Bold,
                    fontSize = 14.sp
                )
                Text(
                    text = "إعادة ضبط",
                    color = VfCyan,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.clickable { onReset() }
                )
            }

            StudioSlider(
                label = "الطبقة (Pitch)",
                valueText = "${formatSigned(config.pitchSemitones)} st",
                value = config.pitchSemitones,
                range = -12f..12f,
                accent = VfCyan,
                onValueChange = onPitchChange
            )
            StudioSlider(
                label = "الخصائص الصوتية (Formant)",
                valueText = formatSigned(config.formantShift * 100f) + "%",
                value = config.formantShift,
                range = -1f..1f,
                accent = VfViolet,
                onValueChange = onFormantChange
            )
            StudioSlider(
                label = "مستوى الإخراج (Gain)",
                valueText = "${formatSigned(config.gainDb)} dB",
                value = config.gainDb,
                range = -12f..12f,
                accent = VfEmerald,
                onValueChange = onGainChange
            )
        }
    }
}

@Composable
private fun EqRackCard(
    bands: List<Float>,
    onBandChange: (Int, Float) -> Unit
) {
    val labels = listOf("60Hz", "250Hz", "1kHz", "3.5kHz", "8kHz")
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, VfBorder)
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Text(
                text = "معادل الترددات (5-Band EQ)",
                color = VfTextPrimary,
                fontWeight = FontWeight.Bold,
                fontSize = 14.sp
            )
            labels.forEachIndexed { idx, freq ->
                val v = bands.getOrElse(idx) { 0f }
                StudioSlider(
                    label = freq,
                    valueText = "${formatSigned(v)} dB",
                    value = v,
                    range = -12f..12f,
                    accent = VfCyan,
                    onValueChange = { onBandChange(idx, it) }
                )
            }
        }
    }
}

@Composable
private fun AdvancedFxCard(
    expanded: Boolean,
    config: VoiceConfig,
    onToggleExpand: () -> Unit,
    onUpdate: ((VoiceConfig) -> VoiceConfig) -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, VfBorder)
    ) {
        Column(modifier = Modifier.padding(14.dp)) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { onToggleExpand() },
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column {
                    Text(
                        text = "المؤثرات والفلاتر المتقدمة (FX Rack)",
                        color = VfTextPrimary,
                        fontWeight = FontWeight.Bold,
                        fontSize = 14.sp
                    )
                    Text(
                        text = "روبوت • صدى • كورس • راديو • همس • بوابة ضوضاء",
                        color = VfTextMuted,
                        fontSize = 11.sp
                    )
                }
                Text(
                    text = if (expanded) "إخفاء ▲" else "فتح ▼",
                    color = VfCyan,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.Bold
                )
            }

            AnimatedVisibility(visible = expanded) {
                Column(
                    modifier = Modifier.padding(top = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    HorizontalDivider(color = VfBorder)
                    StudioSlider(
                        label = "تردد الروبوت (Ring Mod)",
                        valueText = "${config.robotFreqHz.roundToInt()} Hz",
                        value = config.robotFreqHz,
                        range = 0f..350f,
                        accent = VfEmerald,
                        onValueChange = { v -> onUpdate { it.copy(robotFreqHz = v, robotMix = if (v > 5f) maxOf(it.robotMix, 0.7f) else 0f) } }
                    )
                    StudioSlider(
                        label = "تأخير الصدى (Echo)",
                        valueText = "${config.echoDelayMs.roundToInt()} ms",
                        value = config.echoDelayMs,
                        range = 0f..400f,
                        accent = VfViolet,
                        onValueChange = { v -> onUpdate { it.copy(echoDelayMs = v, echoMix = if (v > 10f) maxOf(it.echoMix, 0.35f) else 0f, echoFeedback = if (v > 10f) maxOf(it.echoFeedback, 0.35f) else 0f) } }
                    )
                    StudioSlider(
                        label = "عمق الكورس (Chorus)",
                        valueText = "${(config.chorusMix * 100).roundToInt()}%",
                        value = config.chorusMix,
                        range = 0f..1f,
                        accent = VfCyan,
                        onValueChange = { v -> onUpdate { it.copy(chorusMix = v, chorusDepthMs = if (v > 0.02f) 7f else 0f) } }
                    )
                    StudioSlider(
                        label = "تشبع الصوت (Drive)",
                        valueText = "${(config.drive * 100).roundToInt()}%",
                        value = config.drive,
                        range = 0f..1f,
                        accent = VfAmber,
                        onValueChange = { v -> onUpdate { it.copy(drive = v) } }
                    )
                    StudioSlider(
                        label = "تقطيع رقمي (Bitcrush)",
                        valueText = "${config.bitcrushBits.roundToInt()} bit",
                        value = config.bitcrushBits,
                        range = 4f..16f,
                        accent = VfAmber,
                        onValueChange = { v -> onUpdate { it.copy(bitcrushBits = v) } }
                    )
                    StudioSlider(
                        label = "بوابة الضوضاء (Noise Gate)",
                        valueText = "${config.noiseGateDb.roundToInt()} dB",
                        value = config.noiseGateDb,
                        range = -80f..-15f,
                        accent = VfEmerald,
                        onValueChange = { v -> onUpdate { it.copy(noiseGateDb = v) } }
                    )
                    StudioSlider(
                        label = "مزج التأثير (Wet Mix)",
                        valueText = "${(config.wetMix * 100).roundToInt()}%",
                        value = config.wetMix,
                        range = 0f..1f,
                        accent = VfCyan,
                        onValueChange = { v -> onUpdate { it.copy(wetMix = v) } }
                    )
                }
            }
        }
    }
}

@Composable
private fun ZeroLeakGuardCard(
    config: VoiceConfig,
    onToggleZeroLeak: () -> Unit,
    onToggleBlockMr: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, if (config.zeroLeak) VfCyan.copy(alpha = 0.45f) else VfBorder)
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Text(
                text = "حماية منع التسريب (Zero-Leak Guard)",
                color = VfTextPrimary,
                fontWeight = FontWeight.Bold,
                fontSize = 14.sp
            )

            GuardSwitchRow(
                title = "وضع الإغلاق الآمن (Fail-Closed)",
                subtitle = "كتم الميكروفون بدلاً من تمرير صوتك الأصلي عند أي خطأ أو صيغة غير مدعومة",
                checked = config.zeroLeak,
                onToggle = onToggleZeroLeak
            )
            HorizontalDivider(color = VfBorder)
            GuardSwitchRow(
                title = "حظر MediaRecorder الخام",
                subtitle = "يمنع التطبيقات من الالتفاف على هوك الصوت عبر MediaRecorder",
                checked = config.blockMediaRecorder,
                onToggle = onToggleBlockMr
            )
        }
    }
}

@Composable
private fun GuardSwitchRow(
    title: String,
    subtitle: String,
    checked: Boolean,
    onToggle: () -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { onToggle() },
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Column(modifier = Modifier.weight(1f).padding(end = 10.dp)) {
            Text(title, color = VfTextPrimary, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
            Text(subtitle, color = VfTextMuted, fontSize = 11.sp, lineHeight = 14.sp)
        }
        Switch(
            checked = checked,
            onCheckedChange = { onToggle() },
            colors = SwitchDefaults.colors(
                checkedThumbColor = VfVoid,
                checkedTrackColor = VfCyan
            )
        )
    }
}

@Composable
private fun CompactActionCard(
    modifier: Modifier,
    title: String,
    subtitle: String,
    iconRes: Int,
    accent: Color,
    onClick: () -> Unit
) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(16.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, VfBorder),
        onClick = onClick
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Icon(
                imageVector = ImageVector.vectorResource(iconRes),
                contentDescription = null,
                tint = accent,
                modifier = Modifier.size(24.dp)
            )
            Text(title, color = VfTextPrimary, fontWeight = FontWeight.SemiBold, fontSize = 13.sp, maxLines = 1)
            Text(subtitle, color = VfTextMuted, fontSize = 11.sp, maxLines = 1)
        }
    }
}

@Composable
private fun StudioSlider(
    label: String,
    valueText: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    accent: Color,
    onValueChange: (Float) -> Unit
) {
    var dragging by remember { mutableStateOf(false) }
    var localValue by remember(value) { mutableFloatStateOf(value.coerceIn(range.start, range.endInclusive)) }
    val displayVal = if (dragging) localValue else value.coerceIn(range.start, range.endInclusive)

    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text(label, color = VfTextSecondary, fontSize = 12.sp)
            // Isolate numeric units in LTR so Arabic BiDi never flips "-4.2 st"
            Text("\u2066$valueText\u2069", color = accent, fontSize = 12.sp, fontWeight = FontWeight.Bold)
        }
        CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
            Slider(
                value = displayVal,
                onValueChange = { next ->
                    dragging = true
                    localValue = next
                    onValueChange(next)
                },
                onValueChangeFinished = {
                    dragging = false
                    onValueChange(localValue)
                },
                valueRange = range,
                colors = SliderDefaults.colors(
                    thumbColor = accent,
                    activeTrackColor = accent,
                    inactiveTrackColor = VfSurfaceHigh
                )
            )
        }
    }
}

private fun formatSigned(value: Float): String {
    val rounded = (value * 10f).roundToInt() / 10f
    return if (rounded > 0f) "+$rounded" else "$rounded"
}
