package org.panbooru.app.shell

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.Job
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.REMOVAL_HOLD_MS

/** A toast's button. Running it dismisses the toast. */
data class ToastAction(val label: String, val run: suspend () -> Unit)

/**
 * One toast at a time (a new one replaces the shown one), drawn by [ToastHost]. A plain toast
 * stays 5 s; one with an action (Undo) stays for the removal hold, since the action works that
 * long. Main thread only. The hold is timed here, not in the composition, so a waiting toast
 * never keeps the UI from going idle.
 */
class Toaster {
    internal class Toast(val text: String, val action: ToastAction?)

    private val scope = MainScope()
    private var timeout: Job? = null

    internal var current by mutableStateOf<Toast?>(null)
        private set

    fun show(text: String, action: ToastAction? = null) {
        val toast = Toast(text, action)
        current = toast
        timeout?.cancel()
        timeout = scope.launch {
            delay(if (action != null) REMOVAL_HOLD_MS else 5_000L)
            dismiss(toast)
        }
    }

    internal fun dismiss(toast: Toast) {
        if (current === toast) current = null
    }
}

val LocalToaster = staticCompositionLocalOf<Toaster> { error("No Toaster provided") }

/** The toast pill (info colours of `ToastPill.qml`). Place it where toasts belong: above the bottom bar. */
@Composable
fun ToastHost(toaster: Toaster, modifier: Modifier = Modifier) {
    val scope = rememberCoroutineScope()
    val toast = toaster.current
    AnimatedContent(
        targetState = toast,
        transitionSpec = { (fadeIn() + slideInVertically { it / 2 }) togetherWith fadeOut() },
        contentAlignment = Alignment.BottomCenter,
        modifier = modifier,
        label = "toast",
    ) { shown ->
        if (shown == null) return@AnimatedContent
        Row(
            Modifier
                .padding(horizontal = 16.dp)
                .heightIn(min = 40.dp)
                .background(PbColors.popupBg, CircleShape)
                .border(1.dp, PbColors.popupBorder, CircleShape)
                .semantics { liveRegion = LiveRegionMode.Polite }
                .padding(start = 16.dp, end = if (shown.action != null) 6.dp else 16.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Text(shown.text, color = Color(0xFFE8ECF4), fontSize = 13.sp, modifier = Modifier.padding(vertical = 8.dp))
            val action = shown.action
            if (action != null) {
                Box(
                    Modifier
                        .background(PbColors.blue.copy(alpha = 0.16f), CircleShape)
                        .clickable(role = Role.Button) {
                            toaster.dismiss(shown)
                            scope.launch { action.run() }
                        }
                        .padding(horizontal = 14.dp, vertical = 6.dp),
                ) { Text(action.label, color = PbColors.blue, fontSize = 13.sp, fontWeight = FontWeight.SemiBold) }
            }
        }
    }
}
