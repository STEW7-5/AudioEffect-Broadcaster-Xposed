package me.express016.audioeffectbroadcasterxposed.ui.bottomsheets

import android.content.pm.ApplicationInfo
import android.graphics.drawable.Drawable

data class AppUiModel(
    val packageName: String,
    val label: String,
    val icon: Drawable
)
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CheckboxDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.RectangleShape
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.vectorResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import coil3.compose.AsyncImage
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import me.express016.audioeffectbroadcasterxposed.R
import me.express016.audioeffectbroadcasterxposed.ui.screens.home.HomeViewModel
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfBorder
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfCyan
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfEmerald
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfSurfaceHigh
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfTextMuted
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfTextPrimary
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfTextSecondary
import me.express016.audioeffectbroadcasterxposed.ui.theme.VfVoid

@Composable
fun MicAppsSheetContent(viewModel: HomeViewModel) {
    val context = LocalContext.current
    val pm = remember { context.packageManager }
    val selectedApps by viewModel.micTargetApps.collectAsStateWithLifecycle()
    val allAppsMic by viewModel.allAppsMic.collectAsStateWithLifecycle()
    val settingsLoaded by viewModel.settingsLoaded.collectAsStateWithLifecycle()

    var installedApps by remember { mutableStateOf<List<AppUiModel>>(emptyList()) }
    var isLoading by remember { mutableStateOf(true) }
    var searchQuery by remember { mutableStateOf("") }

    LaunchedEffect(settingsLoaded) {
        if (!settingsLoaded) return@LaunchedEffect
        val initialSelected = selectedApps
        installedApps = withContext(Dispatchers.IO) {
            pm.getInstalledApplications(0)
                .filter { info ->
                    val isUserApp = (info.flags and ApplicationInfo.FLAG_SYSTEM) == 0
                    val isPreselected = initialSelected.contains(info.packageName)
                    val isMeet = info.packageName.contains("tachyon") ||
                        info.packageName.contains("meetings")
                    (isUserApp || isPreselected || isMeet) &&
                        info.enabled &&
                        info.packageName != context.packageName
                }
                .map { info ->
                    AppUiModel(
                        packageName = info.packageName,
                        label = pm.getApplicationLabel(info).toString(),
                        icon = pm.getApplicationIcon(info)
                    )
                }
                .distinctBy { it.packageName }
                .sortedWith(
                    compareByDescending<AppUiModel> { initialSelected.contains(it.packageName) }
                        .thenBy { it.label.lowercase() }
                )
        }
        isLoading = false
    }

    // Snapshot initial selection once so rows do not jump when user taps checkboxes
    val filteredList = remember(searchQuery, installedApps) {
        if (searchQuery.isBlank()) installedApps
        else installedApps.filter {
            it.label.contains(searchQuery, ignoreCase = true) ||
                it.packageName.contains(searchQuery, ignoreCase = true)
        }
    }

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .imePadding()
            .padding(horizontal = 16.dp)
            .padding(bottom = 16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Text(
            text = "التطبيقات المستهدفة للميكروفون",
            style = MaterialTheme.typography.titleLarge,
            fontWeight = FontWeight.Bold,
            color = VfTextPrimary
        )
        Text(
            text = "يشمل Google Meet وWhatsApp وDiscord وأي تطبيق يستخدم AudioRecord أو AAudio / OpenSL ES.",
            style = MaterialTheme.typography.bodySmall,
            color = VfTextSecondary
        )

        // All Apps Global Mode Toggle
        Surface(
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(16.dp),
            color = VfSurfaceHigh,
            border = BorderStroke(1.dp, if (allAppsMic) VfEmerald else VfBorder),
            onClick = { viewModel.toggleAllAppsMic() }
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 14.dp, vertical = 12.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = "تفعيل على كل تطبيقات الجهاز",
                        fontWeight = FontWeight.SemiBold,
                        fontSize = 14.sp,
                        color = VfTextPrimary
                    )
                    Text(
                        text = "يشمل أي تطبيق يستخدم الميكروفون تلقائياً",
                        fontSize = 11.sp,
                        color = VfTextSecondary
                    )
                }
                Switch(
                    checked = allAppsMic,
                    onCheckedChange = { viewModel.toggleAllAppsMic() },
                    colors = SwitchDefaults.colors(
                        checkedThumbColor = VfVoid,
                        checkedTrackColor = VfEmerald
                    )
                )
            }
        }

        HorizontalDivider(color = VfBorder)

        if (isLoading) {
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(vertical = 32.dp),
                contentAlignment = Alignment.Center
            ) {
                CircularProgressIndicator(color = VfCyan)
            }
        } else {
            OutlinedTextField(
                value = searchQuery,
                onValueChange = { searchQuery = it },
                modifier = Modifier.fillMaxWidth(),
                placeholder = { Text("ابحث عن Meet أو WhatsApp...") },
                leadingIcon = {
                    Icon(
                        ImageVector.vectorResource(R.drawable.outline_search_24),
                        contentDescription = null
                    )
                },
                trailingIcon = {
                    if (searchQuery.isNotEmpty()) {
                        IconButton(onClick = { searchQuery = "" }) {
                            Icon(
                                ImageVector.vectorResource(R.drawable.outline_close_24),
                                contentDescription = null
                            )
                        }
                    }
                },
                singleLine = true,
                shape = RoundedCornerShape(14.dp)
            )

            LazyColumn(
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(max = 380.dp)
            ) {
                itemsIndexed(
                    items = filteredList,
                    key = { _, app -> app.packageName }
                ) { index, app ->
                    val shape = when {
                        filteredList.size == 1 -> RoundedCornerShape(16.dp)
                        index == 0 -> RoundedCornerShape(topStart = 16.dp, topEnd = 16.dp)
                        index == filteredList.size - 1 -> RoundedCornerShape(
                            bottomStart = 16.dp,
                            bottomEnd = 16.dp
                        )
                        else -> RectangleShape
                    }
                    val checked = selectedApps.contains(app.packageName)

                    Surface(
                        modifier = Modifier.fillMaxWidth(),
                        shape = shape,
                        color = VfSurfaceHigh,
                        onClick = { viewModel.toggleMicApp(app.packageName) }
                    ) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 12.dp, vertical = 10.dp),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            AsyncImage(
                                model = app.icon,
                                contentDescription = null,
                                modifier = Modifier.size(38.dp)
                            )
                            Column(
                                modifier = Modifier
                                    .weight(1f)
                                    .padding(horizontal = 12.dp)
                            ) {
                                Text(
                                    text = app.label,
                                    color = VfTextPrimary,
                                    fontWeight = FontWeight.Medium,
                                    fontSize = 14.sp,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                                Text(
                                    text = app.packageName,
                                    color = VfTextMuted,
                                    fontSize = 11.sp,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                    style = MaterialTheme.typography.bodySmall.copy(
                                        textDirection = TextDirection.Ltr
                                    )
                                )
                            }
                            Checkbox(
                                checked = checked,
                                onCheckedChange = { viewModel.toggleMicApp(app.packageName) },
                                colors = CheckboxDefaults.colors(
                                    checkedColor = VfCyan,
                                    checkmarkColor = VfSurfaceHigh
                                )
                            )
                        }
                    }

                    if (index < filteredList.size - 1) {
                        Spacer(modifier = Modifier.height(2.dp))
                    }
                }
            }
        }
    }
}
