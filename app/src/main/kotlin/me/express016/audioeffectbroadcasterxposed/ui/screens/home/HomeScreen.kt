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
import androidx.compose.foundation.layout.navigationBarsPadding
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
import androidx.compose.runtime.saveable.rememberSaveable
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
import me.express016.audioeffectbroadcasterxposed.ui.bottomsheets.MicAppsSheetContent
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

private enum class StudioTab(val title: String) {
    VOICES("الأصوات"),
    TUNING("الضبط"),
    APPS("التطبيقات")
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun HomeScreen(
    viewModel: HomeViewModel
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

    var activeTab by rememberSaveable { mutableStateOf(StudioTab.VOICES) }
    var selectedCategory by rememberSaveable { mutableStateOf(PresetCategory.ALL) }
    var showEqAndFx by rememberSaveable { mutableStateOf(false) }
    var micPermissionDenied by rememberSaveable { mutableStateOf(false) }
    var showHeadsetConfirm by rememberSaveable { mutableStateOf(false) }

    val settingsLoaded by viewModel.settingsLoaded.collectAsStateWithLifecycle()
    val micPermLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestPermission()
    ) { granted ->
        if (granted) {
            micPermissionDenied = false
            if (!viewModel.hasHeadsetConnected()) {
                showHeadsetConfirm = true
            } else {
                viewModel.startPreviewConfirmed()
            }
        } else {
            micPermissionDenied = true
            viewModel.showInfoMessage("يلزم إذن الميكروفون لتجربة صوتك")
        }
    }

    val lifecycleOwner = LocalLifecycleOwner.current
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_STOP) viewModel.stopPreview()
            if (event == Lifecycle.Event.ON_RESUME) {
                val granted = ContextCompat.checkSelfPermission(
                    context, Manifest.permission.RECORD_AUDIO
                ) == PackageManager.PERMISSION_GRANTED
                if (granted) micPermissionDenied = false
                else if (micPermissionDenied) micPermissionDenied = true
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

    Scaffold(
        containerColor = VfVoid,
        bottomBar = {
            StudioBottomBar(
                activeTab = activeTab,
                onSelect = { activeTab = it }
            )
        }
    ) { innerPadding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .background(
                    Brush.verticalGradient(
                        colors = listOf(Color(0xFF0C1222), VfVoid, Color(0xFF06080D))
                    )
                )
                .padding(innerPadding)
        ) {
            // Compact pinned header + hero control deck (zero scrolling clutter!)
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 12.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                TopHeaderBar(
                    zygiskStatus = zygiskStatus,
                    zeroLeak = config.zeroLeak,
                    onSyncClick = { viewModel.refreshZygiskStatus() }
                )

                AnimatedVisibility(visible = syncMessage != null) {
                    Surface(
                        modifier = Modifier.fillMaxWidth(),
                        shape = RoundedCornerShape(12.dp),
                        color = VfCyan.copy(alpha = 0.14f),
                        border = BorderStroke(1.dp, VfCyan.copy(alpha = 0.4f))
                    ) {
                        Text(
                            text = syncMessage.orEmpty(),
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                            color = VfCyan,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.Medium
                        )
                    }
                }

                AnimatedVisibility(visible = micPermissionDenied) {
                    Surface(
                        modifier = Modifier.fillMaxWidth(),
                        shape = RoundedCornerShape(12.dp),
                        color = VfCrimson.copy(alpha = 0.14f),
                        border = BorderStroke(1.dp, VfCrimson.copy(alpha = 0.45f))
                    ) {
                        Row(
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Text(
                                text = "إذن الميكروفون مطلوب لتجربة الصوت",
                                color = VfTextPrimary,
                                fontSize = 12.sp,
                                modifier = Modifier.weight(1f)
                            )
                            Text(
                                text = "فتح الإعدادات",
                                color = VfCrimson,
                                fontSize = 12.sp,
                                fontWeight = FontWeight.Bold,
                                modifier = Modifier.clickable {
                                    context.startActivity(
                                        Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS).apply {
                                            data = Uri.fromParts("package", context.packageName, null)
                                        }
                                    )
                                }
                            )
                        }
                    }
                }

                CompactHeroDeck(
                    config = config,
                    isPreviewRunning = isPreviewRunning,
                    previewLevel = previewLevel,
                    onToggleMaster = { viewModel.toggleMasterEnabled() },
                    onToggleMute = { viewModel.toggleMuteMic() },
                    onTogglePreview = {
                        val granted = ContextCompat.checkSelfPermission(
                            context, Manifest.permission.RECORD_AUDIO
                        ) == PackageManager.PERMISSION_GRANTED
                        if (isPreviewRunning) {
                            viewModel.stopPreview()
                        } else if (!granted) {
                            micPermLauncher.launch(Manifest.permission.RECORD_AUDIO)
                        } else if (config.muteMic) {
                            viewModel.showInfoMessage("الميكروفون مكتوم حالياً — ألغِ الكتم أولاً لتجربة صوتك")
                        } else if (!viewModel.hasHeadsetConnected()) {
                            showHeadsetConfirm = true
                        } else {
                            viewModel.startPreviewConfirmed()
                        }
                    }
                )
            }

            // Tabbed calm content area
            LazyColumn(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f),
                contentPadding = PaddingValues(horizontal = 16.dp, vertical = 6.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                when (activeTab) {
                    StudioTab.VOICES -> {
                        item {
                            PresetCategoryRow(
                                selected = selectedCategory,
                                onSelect = { selectedCategory = it }
                            )
                        }
                        item {
                            SpaciousPresetsGrid(
                                category = selectedCategory,
                                selected = config.preset,
                                onSelect = { viewModel.selectPreset(it) }
                            )
                        }
                    }

                    StudioTab.TUNING -> {
                        item {
                            VoiceCleanupCard(
                                config = config,
                                onTogglePolish = { viewModel.toggleVocalPolish() },
                                onLiftChange = { v -> viewModel.updateVoiceParam { it.copy(softLiftAmount = v) } },
                                onDeRaspChange = { v -> viewModel.updateVoiceParam { it.copy(deRaspAmount = v) } },
                                onDeEssChange = { v -> viewModel.updateVoiceParam { it.copy(deEssAmount = v) } },
                                onHissCutChange = { v -> viewModel.updateVoiceParam { it.copy(hissCutAmount = v) } }
                            )
                        }
                        item {
                            ToneAndPitchCard(
                                config = config,
                                onPitchChange = { v -> viewModel.updateVoiceParam { it.copy(pitchSemitones = v) } },
                                onFormantChange = { v -> viewModel.updateVoiceParam { it.copy(formantShift = v) } },
                                onGainChange = { v -> viewModel.updateVoiceParam { it.copy(gainDb = v) } },
                                onReset = { viewModel.resetCustomParameters() }
                            )
                        }
                        item {
                            CollapsibleEqAndFxCard(
                                expanded = showEqAndFx,
                                config = config,
                                onToggleExpand = { showEqAndFx = !showEqAndFx },
                                onBandChange = { idx, db -> viewModel.updateEqBand(idx, db) },
                                onUpdate = { viewModel.updateVoiceParam(it) }
                            )
                        }
                    }

                    StudioTab.APPS -> {
                        item {
                            val count = micTargetApps.size
                            val targetSubtitle = when {
                                allAppsMic -> "مفعّل على كل تطبيقات الجهاز"
                                count == 0 -> "لم يُختر أي تطبيق بعد (اضغط للاختيار)"
                                count == 1 -> "مفعّل على تطبيق واحد"
                                count == 2 -> "مفعّل على تطبيقين"
                                count in 3..10 -> "مفعّل على $count تطبيقات"
                                else -> "مفعّل على $count تطبيقاً"
                            }
                            SimpleActionCard(
                                title = "تطبيقات الميكروفون",
                                subtitle = targetSubtitle,
                                badge = if (allAppsMic) "الكل" else "$count",
                                accent = VfViolet,
                                iconRes = R.drawable.outline_android_24,
                                onClick = { viewModel.openSheet(SheetType.MIC_TARGET_APPS) }
                            )
                        }
                        item {
                            SafetyProtectionCard(
                                config = config,
                                onToggleZeroLeak = { viewModel.toggleZeroLeak() }
                            )
                        }
                        item {
                            ZygiskEngineStatusCard(
                                status = zygiskStatus,
                                onSyncClick = { viewModel.refreshZygiskStatus() }
                            )
                        }
                    }
                }
                item { Spacer(modifier = Modifier.height(12.dp)) }
            }
        }

        if (showHeadsetConfirm) {
            androidx.compose.material3.AlertDialog(
                onDismissRequest = { showHeadsetConfirm = false },
                containerColor = VfSurface,
                title = {
                    Text("لا توجد سماعة متصلة", color = VfTextPrimary, fontWeight = FontWeight.Bold)
                },
                text = {
                    Text(
                        "تشغيل التجربة على السماعة الخارجية قد يسبب صفيراً أو صدى عالياً. يُنصح بتوصيل سماعة أذن أو المتابعة بصوت منخفض.",
                        color = VfTextSecondary,
                        fontSize = 13.sp
                    )
                },
                confirmButton = {
                    Button(
                        onClick = {
                            showHeadsetConfirm = false
                            viewModel.startPreviewConfirmed()
                        },
                        colors = ButtonDefaults.buttonColors(containerColor = VfCyan, contentColor = VfVoid)
                    ) {
                        Text("متابعة التجربة", fontWeight = FontWeight.Bold)
                    }
                },
                dismissButton = {
                    OutlinedButton(onClick = { showHeadsetConfirm = false }) {
                        Text("إلغاء", color = VfTextSecondary)
                    }
                }
            )
        }

        if (viewModel.currentSheet != SheetType.NONE) {
            val modalSheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
            ModalBottomSheet(
                onDismissRequest = { viewModel.dismissSheet() },
                sheetState = modalSheetState,
                containerColor = VfSurface,
                dragHandle = { BottomSheetDefaults.DragHandle(width = 52.dp, color = VfBorder) }
            ) {
                when (viewModel.currentSheet) {
                    SheetType.MIC_TARGET_APPS -> MicAppsSheetContent(viewModel)
                    SheetType.NONE -> Unit
                }
            }
        }
    }
}

@Composable
private fun TopHeaderBar(
    zygiskStatus: ZygiskStatus,
    zeroLeak: Boolean,
    onSyncClick: () -> Unit
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Column(
            modifier = Modifier.weight(1f).padding(end = 8.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.End
                ) {
                    Text(
                        text = "VoiceForge X",
                        color = VfTextPrimary,
                        fontSize = 21.sp,
                        fontWeight = FontWeight.ExtraBold,
                        maxLines = 1
                    )
                    Spacer(modifier = Modifier.width(8.dp))
                    Text(
                        text = "v${BuildConfig.VERSION_NAME}",
                        color = VfTextMuted,
                        fontSize = 11.sp,
                        fontWeight = FontWeight.SemiBold,
                        maxLines = 1
                    )
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                MiniDotStatus("Zygisk", zygiskStatus.moduleInstalled, VfViolet)
                MiniDotStatus("مزامنة حيّة", zygiskStatus.moduleInstalled && zygiskStatus.lastSyncOk, VfEmerald)
                MiniDotStatus("الحماية", zeroLeak, VfCyan)
            }
        }

        Surface(
            shape = CircleShape,
            color = VfSurfaceHigh,
            border = BorderStroke(1.dp, VfBorder)
        ) {
            IconButton(onClick = onSyncClick, modifier = Modifier.size(40.dp)) {
                Icon(
                    imageVector = ImageVector.vectorResource(R.drawable.outline_refresh_24),
                    contentDescription = "تحديث ومزامنة",
                    tint = VfCyan,
                    modifier = Modifier.size(20.dp)
                )
            }
        }
    }
}

@Composable
private fun MiniDotStatus(label: String, active: Boolean, activeColor: Color) {
    val c = if (active) activeColor else VfAmber
    Row(verticalAlignment = Alignment.CenterVertically) {
        Box(
            modifier = Modifier
                .size(6.dp)
                .clip(CircleShape)
                .background(c)
        )
        Spacer(modifier = Modifier.width(4.dp))
        Text(text = label, color = c, fontSize = 11.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, softWrap = false)
    }
}

@Composable
private fun CompactHeroDeck(
    config: VoiceConfig,
    isPreviewRunning: Boolean,
    previewLevel: Float,
    onToggleMaster: () -> Unit,
    onToggleMute: () -> Unit,
    onTogglePreview: () -> Unit
) {
    val accent by animateColorAsState(
        targetValue = when {
            config.muteMic -> VfCrimson
            config.enabled -> Color(config.preset.accentHex)
            else -> VfBorder
        },
        label = "heroAccent"
    )

    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(20.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, accent.copy(alpha = if (config.enabled || config.muteMic) 0.65f else 1f))
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .background(
                    Brush.linearGradient(listOf(accent.copy(alpha = 0.14f), Color.Transparent))
                )
                .padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = when {
                            config.muteMic -> "الميكروفون مكتوم"
                            config.enabled -> config.preset.nameAr
                            else -> "متوقف حالياً"
                        },
                        color = VfTextPrimary,
                        fontWeight = FontWeight.Bold,
                        fontSize = 17.sp,
                        maxLines = 1
                    )
                    Text(
                        text = when {
                            config.muteMic -> "التطبيقات المستهدفة تستقبل صمتاً الآن"
                            config.enabled -> config.preset.shortDesc
                            else -> "متوقف في التطبيقات — فعّل المفتاح ليعمل في واتساب وميت"
                        },
                        color = VfTextSecondary,
                        fontSize = 12.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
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

            SlimWaveformBar(
                active = config.enabled || isPreviewRunning,
                level = if (isPreviewRunning) previewLevel else if (config.enabled) 0.25f else 0.04f,
                muted = config.muteMic,
                color = if (config.muteMic) VfCrimson else Color(config.preset.accentHex)
            )

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Button(
                    onClick = onToggleMute,
                    modifier = Modifier.weight(1f).height(40.dp),
                    shape = RoundedCornerShape(12.dp),
                    contentPadding = PaddingValues(horizontal = 8.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (config.muteMic) VfCrimson else VfSurfaceHigh,
                        contentColor = if (config.muteMic) Color.White else VfCrimson
                    ),
                    border = BorderStroke(1.dp, VfCrimson.copy(alpha = 0.45f))
                ) {
                    Text(
                        text = if (config.muteMic) "إلغاء الكتم" else "كتم فوري",
                        fontWeight = FontWeight.Bold,
                        fontSize = 13.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }

                OutlinedButton(
                    onClick = onTogglePreview,
                    modifier = Modifier.weight(1f).height(40.dp),
                    shape = RoundedCornerShape(12.dp),
                    contentPadding = PaddingValues(horizontal = 8.dp),
                    border = BorderStroke(1.dp, if (isPreviewRunning) VfEmerald else VfCyan),
                    colors = ButtonDefaults.outlinedButtonColors(
                        containerColor = if (isPreviewRunning) VfEmerald.copy(alpha = 0.16f) else Color.Transparent,
                        contentColor = if (isPreviewRunning) VfEmerald else VfCyan
                    )
                ) {
                    Text(
                        text = if (isPreviewRunning) "إيقاف التجربة" else "جرّب صوتك",
                        fontWeight = FontWeight.Bold,
                        fontSize = 13.sp,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }
        }
    }
}

@Composable
private fun SlimWaveformBar(active: Boolean, level: Float, muted: Boolean, color: Color) {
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
    } else 0f

    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .height(34.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(Color(0xFF070A12))
    ) {
        val barCount = 32
        val gap = 4.dp.toPx()
        val barW = (size.width - gap * (barCount - 1) - 16.dp.toPx()) / barCount
        val centerY = size.height / 2f
        for (i in 0 until barCount) {
            val norm = i.toFloat() / barCount
            val amp = if (muted || !active) 0.10f else {
                val env = sin(norm * Math.PI).toFloat()
                val ripple = abs(sin(norm * 10f + phase)).coerceIn(0.18f, 1f)
                (0.14f + ripple * env * (0.45f + level * 1.9f)).coerceIn(0.10f, 0.92f)
            }
            val h = size.height * amp
            val x = 8.dp.toPx() + i * (barW + gap)
            drawRoundRect(
                color = if (muted) VfCrimson.copy(alpha = 0.35f) else color.copy(alpha = 0.45f + 0.5f * amp),
                topLeft = Offset(x, centerY - h / 2f),
                size = Size(barW, h),
                cornerRadius = CornerRadius(barW / 2f, barW / 2f)
            )
        }
    }
}

@Composable
private fun PresetCategoryRow(selected: PresetCategory, onSelect: (PresetCategory) -> Unit) {
    LazyRow(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        items(items = PresetCategory.entries, key = { it.name }) { cat ->
            val active = cat == selected
            Surface(
                modifier = Modifier
                    .clip(RoundedCornerShape(12.dp))
                    .clickable { onSelect(cat) },
                shape = RoundedCornerShape(12.dp),
                color = if (active) VfCyan.copy(alpha = 0.18f) else VfSurface,
                border = BorderStroke(1.dp, if (active) VfCyan else VfBorder)
            ) {
                Text(
                    text = cat.titleAr,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp),
                    color = if (active) VfCyan else VfTextSecondary,
                    fontSize = 13.sp,
                    fontWeight = if (active) FontWeight.Bold else FontWeight.Medium
                )
            }
        }
    }
}

@Composable
private fun SpaciousPresetsGrid(
    category: PresetCategory,
    selected: VoicePreset,
    onSelect: (VoicePreset) -> Unit
) {
    val filtered = remember(category) {
        if (category == PresetCategory.ALL) VoicePreset.entries
        else VoicePreset.entries.filter { it.category == category || it == VoicePreset.CUSTOM }
    }
    val rows = remember(filtered) { filtered.chunked(2) }

    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        rows.forEach { rowItems ->
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                rowItems.forEach { preset ->
                    val isSelected = preset == selected
                    val accent = Color(preset.accentHex)
                    Surface(
                        modifier = Modifier
                            .weight(1f)
                            .clip(RoundedCornerShape(16.dp))
                            .clickable { onSelect(preset) },
                        shape = RoundedCornerShape(16.dp),
                        color = if (isSelected) accent.copy(alpha = 0.16f) else VfSurface,
                        border = BorderStroke(
                            width = if (isSelected) 1.5.dp else 1.dp,
                            color = if (isSelected) accent else VfBorder
                        )
                    ) {
                        Column(
                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 12.dp),
                            verticalArrangement = Arrangement.spacedBy(4.dp)
                        ) {
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.SpaceBetween
                            ) {
                                Row(
                                    modifier = Modifier.weight(1f).padding(end = 4.dp),
                                    verticalAlignment = Alignment.CenterVertically
                                ) {
                                    Box(
                                        modifier = Modifier
                                            .size(8.dp)
                                            .clip(CircleShape)
                                            .background(accent)
                                    )
                                    Spacer(modifier = Modifier.width(6.dp))
                                    Text(
                                        text = preset.nameAr,
                                        color = VfTextPrimary,
                                        fontSize = 14.sp,
                                        fontWeight = if (isSelected) FontWeight.Bold else FontWeight.SemiBold,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                }
                                Text(
                                    text = "\u2066${preset.tag}\u2069",
                                    color = accent.copy(alpha = 0.85f),
                                    fontSize = 9.sp,
                                    fontWeight = FontWeight.Bold,
                                    maxLines = 1,
                                    softWrap = false
                                )
                            }
                            Text(
                                text = preset.shortDesc,
                                color = VfTextMuted,
                                fontSize = 11.sp,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                    }
                }
                if (rowItems.size == 1) Spacer(modifier = Modifier.weight(1f))
            }
        }
    }
}

@Composable
private fun VoiceCleanupCard(
    config: VoiceConfig,
    onTogglePolish: () -> Unit,
    onLiftChange: (Float) -> Unit,
    onDeRaspChange: (Float) -> Unit,
    onDeEssChange: (Float) -> Unit,
    onHissCutChange: (Float) -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, if (config.vocalPolishEnabled) VfEmerald.copy(alpha = 0.45f) else VfBorder)
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text("تنعيم وتنقية الصوت", color = VfTextPrimary, fontWeight = FontWeight.Bold, fontSize = 15.sp)
                    Text("معايَر لإزالة الخشونة والشخيخ والهسيس", color = VfTextMuted, fontSize = 11.sp)
                }
                Switch(
                    checked = config.vocalPolishEnabled,
                    onCheckedChange = { onTogglePolish() },
                    colors = SwitchDefaults.colors(checkedThumbColor = VfVoid, checkedTrackColor = VfEmerald)
                )
            }
            HorizontalDivider(color = VfBorder)
            StudioSlider("تفتيح خفيف للنبرة", "+${formatValue(config.softLiftAmount * 3.5f)} درجة", config.softLiftAmount, 0f..1f, VfCyan, onLiftChange)
            StudioSlider("تخفيف الخشونة والنبحة", "${(config.deRaspAmount * 100).roundToInt()}%", config.deRaspAmount, 0f..1f, VfEmerald, onDeRaspChange)
            StudioSlider("تخفيف الصفير والشخيخ", "${(config.deEssAmount * 100).roundToInt()}%", config.deEssAmount, 0f..1f, VfViolet, onDeEssChange)
            StudioSlider("تقليل الهسيس الخلفي", "${(config.hissCutAmount * 100).roundToInt()}%", config.hissCutAmount, 0f..1f, VfAmber, onHissCutChange)
        }
    }
}

@Composable
private fun ToneAndPitchCard(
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
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("النبرة والوضوح", color = VfTextPrimary, fontWeight = FontWeight.Bold, fontSize = 15.sp)
                Text(
                    text = "إرجاع (أنثوي طبيعي)",
                    color = VfCyan,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.SemiBold,
                    modifier = Modifier.clickable { onReset() }
                )
            }
            StudioSlider("ارتفاع الصوت الأساسي", "${formatSigned(config.pitchSemitones)} درجة", config.pitchSemitones, -24f..24f, VfCyan, onPitchChange)
            StudioSlider("طابع الصوت (دافئ ← ناعم)", "${formatSigned(config.formantShift * 100f)}%", config.formantShift, -1f..1f, VfViolet, onFormantChange)
            StudioSlider("مستوى الصوت الخارج", "${formatSigned(config.gainDb)} dB", config.gainDb, -12f..12f, VfEmerald, onGainChange)
        }
    }
}

@Composable
private fun CollapsibleEqAndFxCard(
    expanded: Boolean,
    config: VoiceConfig,
    onToggleExpand: () -> Unit,
    onBandChange: (Int, Float) -> Unit,
    onUpdate: ((VoiceConfig) -> VoiceConfig) -> Unit
) {
    val eqLabels = listOf("عمق الصوت (60Hz)", "دفء الصدر (250Hz)", "منتصف الكلام (1kHz)", "وضوح الحروف (3.5kHz)", "لمعة الهواء (8kHz)")
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, VfBorder)
    ) {
        Column(modifier = Modifier.padding(14.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth().clickable { onToggleExpand() },
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f).padding(end = 8.dp)) {
                    Text("المعادل والمؤثرات الإضافية", color = VfTextPrimary, fontWeight = FontWeight.Bold, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text("توزيع الترددات • صدى • روبوت • ضوضاء", color = VfTextMuted, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Text(
                    text = if (expanded) "إخفاء" else "تعديل",
                    color = VfCyan,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.Bold
                )
            }
            AnimatedVisibility(visible = expanded) {
                Column(modifier = Modifier.padding(top = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    HorizontalDivider(color = VfBorder)
                    eqLabels.forEachIndexed { idx, label ->
                        val v = config.eqBandsDb.getOrElse(idx) { 0f }
                        StudioSlider(label, "${formatSigned(v)} dB", v, -12f..12f, VfCyan) { onBandChange(idx, it) }
                    }
                    HorizontalDivider(color = VfBorder)
                    StudioSlider("تأثير الروبوت", "${config.robotFreqHz.roundToInt()} Hz", config.robotFreqHz, 0f..350f, VfEmerald) { v ->
                        onUpdate { it.copy(robotFreqHz = v, robotMix = if (v > 5f) maxOf(it.robotMix, 0.7f) else 0f) }
                    }
                    StudioSlider("الصدى", "${config.echoDelayMs.roundToInt()} ms", config.echoDelayMs, 0f..400f, VfViolet) { v ->
                        onUpdate { it.copy(echoDelayMs = v, echoMix = if (v > 10f) maxOf(it.echoMix, 0.35f) else 0f, echoFeedback = if (v > 10f) maxOf(it.echoFeedback, 0.35f) else 0f) }
                    }
                    StudioSlider("امتلاء الصوت (Chorus)", "${(config.chorusMix * 100).roundToInt()}%", config.chorusMix, 0f..1f, VfCyan) { v ->
                        onUpdate { it.copy(chorusMix = v, chorusDepthMs = if (v > 0.02f) 7f else 0f) }
                    }
                    StudioSlider("تصفية الضوضاء الخلفية", "${config.noiseGateDb.roundToInt()} dB", config.noiseGateDb, -80f..-15f, VfEmerald) { v ->
                        onUpdate { it.copy(noiseGateDb = v) }
                    }
                    StudioSlider("نسبة دمج التعديل", "${(config.wetMix * 100).roundToInt()}%", config.wetMix, 0f..1f, VfCyan) { v ->
                        onUpdate { it.copy(wetMix = v) }
                    }
                }
            }
        }
    }
}

@Composable
private fun SimpleActionCard(
    title: String,
    subtitle: String,
    badge: String,
    accent: Color,
    iconRes: Int,
    onClick: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, VfBorder),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(14.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier.size(42.dp).clip(RoundedCornerShape(12.dp)).background(accent.copy(alpha = 0.16f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(ImageVector.vectorResource(iconRes), null, tint = accent, modifier = Modifier.size(22.dp))
            }
            Spacer(modifier = Modifier.width(12.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(title, color = VfTextPrimary, fontWeight = FontWeight.Bold, fontSize = 15.sp)
                Text(subtitle, color = VfTextSecondary, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Surface(shape = RoundedCornerShape(8.dp), color = VfSurfaceHigh) {
                Text(badge, modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp), color = VfCyan, fontWeight = FontWeight.Bold, fontSize = 12.sp)
            }
        }
    }
}

@Composable
private fun SafetyProtectionCard(
    config: VoiceConfig,
    onToggleZeroLeak: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, if (config.zeroLeak) VfCyan.copy(alpha = 0.4f) else VfBorder)
    ) {
        Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text("الحماية ومنع تسريب الصوت", color = VfTextPrimary, fontWeight = FontWeight.Bold, fontSize = 15.sp)
            SimpleSwitchRow(
                "كتم تلقائي عند أي خطأ",
                "يمنع وصول صوتك الأصلي إذا تعطلت المعالجة أو كان الترميز غير مدعوم",
                config.zeroLeak,
                onToggleZeroLeak
            )
        }
    }
}

@Composable
private fun SimpleSwitchRow(title: String, subtitle: String, checked: Boolean, onToggle: () -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth().clickable { onToggle() },
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Column(modifier = Modifier.weight(1f).padding(end = 10.dp)) {
            Text(title, color = VfTextPrimary, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
            Text(subtitle, color = VfTextMuted, fontSize = 11.sp)
        }
        Switch(
            checked = checked,
            onCheckedChange = { onToggle() },
            colors = SwitchDefaults.colors(checkedThumbColor = VfVoid, checkedTrackColor = VfCyan)
        )
    }
}

@Composable
private fun ZygiskEngineStatusCard(
    status: ZygiskStatus,
    onSyncClick: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(18.dp),
        color = VfSurface,
        border = BorderStroke(1.dp, if (status.moduleInstalled) VfViolet.copy(alpha = 0.45f) else VfBorder),
        onClick = onSyncClick
    ) {
        Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("محرك Zygisk المستقل", color = VfTextPrimary, fontWeight = FontWeight.Bold, fontSize = 15.sp)
                Text(
                    text = status.moduleVersion,
                    color = if (status.moduleInstalled) VfEmerald else VfAmber,
                    fontSize = 12.sp,
                    fontWeight = FontWeight.Bold
                )
            }
            Text(
                text = "يعمل مباشرة عبر Zygisk (AudioRecord JNI + AAudio + OpenSL ES) مع مزامنة حيّة في الذاكرة — بدون أي اعتماد على LSPosed.",
                color = VfTextMuted,
                fontSize = 11.sp
            )
            Text(
                text = "اضغط لتحديث الحالة وإعادة المزامنة",
                color = VfCyan,
                fontSize = 11.sp,
                fontWeight = FontWeight.SemiBold
            )
        }
    }
}

@Composable
private fun StudioBottomBar(activeTab: StudioTab, onSelect: (StudioTab) -> Unit) {
    Surface(
        color = VfSurface,
        border = BorderStroke(0.5.dp, VfBorder)
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .navigationBarsPadding()
                .padding(horizontal = 16.dp, vertical = 10.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            StudioTab.entries.forEach { tab ->
                val active = tab == activeTab
                Surface(
                    modifier = Modifier
                        .weight(1f)
                        .clip(RoundedCornerShape(14.dp))
                        .clickable { onSelect(tab) },
                    shape = RoundedCornerShape(14.dp),
                    color = if (active) VfCyan.copy(alpha = 0.16f) else Color.Transparent,
                    border = if (active) BorderStroke(1.dp, VfCyan.copy(alpha = 0.55f)) else null
                ) {
                    Box(
                        modifier = Modifier.padding(vertical = 10.dp),
                        contentAlignment = Alignment.Center
                    ) {
                        Text(
                            text = tab.title,
                            color = if (active) VfCyan else VfTextSecondary,
                            fontSize = 13.sp,
                            fontWeight = if (active) FontWeight.Bold else FontWeight.Medium
                        )
                    }
                }
            }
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
    var localValue by remember { mutableFloatStateOf(value.coerceIn(range.start, range.endInclusive)) }
    val clamped = value.coerceIn(range.start, range.endInclusive)
    if (!dragging && localValue != clamped) {
        localValue = clamped
    }
    val displayVal = if (dragging) localValue else clamped

    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            Text(
                label,
                color = VfTextSecondary,
                fontSize = 12.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f).padding(end = 8.dp)
            )
            Text(
                "\u2066$valueText\u2069",
                color = accent,
                fontSize = 12.sp,
                fontWeight = FontWeight.Bold,
                maxLines = 1,
                softWrap = false
            )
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

private fun formatValue(value: Float): String {
    val r = (value * 10f).roundToInt() / 10f
    return "$r"
}

private fun formatSigned(value: Float): String {
    val r = (value * 10f).roundToInt() / 10f
    return if (r > 0f) "+$r" else "$r"
}
