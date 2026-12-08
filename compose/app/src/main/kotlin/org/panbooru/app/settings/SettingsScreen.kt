package org.panbooru.app.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.launch
import org.panbooru.app.Prefs
import org.panbooru.app.SearchBarPosition
import org.panbooru.app.theme.MenuIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult

private val API_KEY_PARAM = Regex("""api_key=([^&\s]+)""")
private val USER_ID_PARAM = Regex("""user_id=([^&\s]+)""")

@Composable
fun SettingsScreen(
    source: Source,
    credentialsConfigured: Boolean,
    rowHeight: Int,
    onRowHeight: (Int) -> Unit,
    searchBarPosition: SearchBarPosition,
    onSearchBarPosition: (SearchBarPosition) -> Unit,
    modifier: Modifier = Modifier,
    onOpenDrawer: () -> Unit = {},
) {
    val scope = rememberCoroutineScope()
    var configured by remember(credentialsConfigured) { mutableStateOf(credentialsConfigured) }
    var userId by remember { mutableStateOf("") }
    var apiKey by remember { mutableStateOf("") }
    var validating by remember { mutableStateOf(false) }
    var status by remember { mutableStateOf("") }
    var statusError by remember { mutableStateOf(false) }
    var height by remember(rowHeight) { mutableFloatStateOf(rowHeight.toFloat()) }

    // Gelbooru shows "&api_key=…&user_id=…": a paste of it fills both fields.
    fun take(text: String): Boolean {
        val key = API_KEY_PARAM.find(text)?.groupValues?.get(1) ?: return false
        val user = USER_ID_PARAM.find(text)?.groupValues?.get(1) ?: return false
        apiKey = key
        userId = user
        return true
    }

    fun validate() {
        if (validating) return
        validating = true
        status = ""
        scope.launch {
            when (val r = source.validate(userId.trim(), apiKey.trim())) {
                is SourceResult.Ok -> {
                    userId = ""
                    apiKey = ""
                    configured = true
                    status = "Credentials saved"
                    statusError = false
                }
                is SourceResult.Failure -> {
                    val base = r.message.ifEmpty { "Validation failed" }
                    status = if (configured) "${base.removeSuffix(".")}. The saved credentials were kept." else base
                    statusError = true
                }
            }
            validating = false
        }
    }

    Column(
        modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .statusBarsPadding()
            .navigationBarsPadding()
            .imePadding()
            .padding(horizontal = 16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = onOpenDrawer) { MenuIcon() }
            Text("Settings", style = MaterialTheme.typography.titleLarge)
        }

        SectionTitle("Gallery")
        Text("Thumbnail size")
        Text("Shared across galleries", style = MaterialTheme.typography.bodySmall)
        Slider(
            value = height,
            onValueChange = { height = it },
            onValueChangeFinished = { onRowHeight(height.toInt()) },
            valueRange = Prefs.MIN_ROW_HEIGHT.toFloat()..Prefs.MAX_ROW_HEIGHT.toFloat(),
            modifier = Modifier.testTag("rowHeight"),
        )
        Text("Search bar")
        SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
            SearchBarPosition.entries.forEachIndexed { i, p ->
                SegmentedButton(
                    selected = p == searchBarPosition,
                    onClick = { onSearchBarPosition(p) },
                    shape = SegmentedButtonDefaults.itemShape(i, SearchBarPosition.entries.size),
                ) { Text(p.name) }
            }
        }

        Spacer(Modifier.height(8.dp))
        SectionTitle("Gelbooru connection")
        if (status.isNotEmpty()) {
            Text(
                status,
                color = if (statusError) PbColors.red else PbColors.green,
                modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite },
            )
        } else if (configured) {
            Text("Credentials saved", color = PbColors.green)
        }
        Text("Stored credentials are never shown", style = MaterialTheme.typography.bodySmall)
        OutlinedTextField(
            value = userId,
            onValueChange = { if (!take(it)) userId = it },
            label = { Text(if (configured) "Enter to replace" else "User ID") },
            singleLine = true,
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number, autoCorrectEnabled = false),
            modifier = Modifier.fillMaxWidth().testTag("userId"),
        )
        OutlinedTextField(
            value = apiKey,
            onValueChange = { if (!take(it)) apiKey = it },
            label = { Text(if (configured) "Enter to replace" else "API key") },
            singleLine = true,
            visualTransformation = PasswordVisualTransformation(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false),
            modifier = Modifier.fillMaxWidth().testTag("apiKey"),
        )
        Text("Validated before it is saved. The stored key cannot be viewed", style = MaterialTheme.typography.bodySmall)
        Button(
            onClick = ::validate,
            enabled = !validating && userId.trim().let { it.isNotEmpty() && it.all(Char::isDigit) } && apiKey.isNotEmpty(),
            modifier = Modifier.testTag("validate"),
        ) { Text(if (validating) "Validating…" else "Validate") }
        Spacer(Modifier.height(24.dp))
    }
}

@Composable
private fun SectionTitle(text: String) {
    Text(text, style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 8.dp))
}

