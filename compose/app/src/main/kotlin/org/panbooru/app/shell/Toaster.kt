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
import kotlinx.coroutines.CoroutineScope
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
 * never keeps the UI from going idle. Timers and actions run in [scope], which outlives any one
 * [ToastHost]: the app's toaster lives in [AppNavigator], so a pending Undo survives recreation.
 */
class Toaster(private val scope: CoroutineScope = MainScope()) {
    internal class Toast(val text: String, val action: ToastAction?)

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

    /** Dismisses [toast] and runs its action here, so closing the host that was tapped cannot cancel it. */
    internal fun runAction(toast: Toast) {
        val action = toast.action ?: return
        dismiss(toast)
        scope.launch { action.run() }
    }
}

val LocalToaster = staticCompositionLocalOf<Toaster> { error("No Toaster provided") }

/** The toast pill (info colours of `ToastPill.qml`). Place it where toasts belong: above the bottom bar. */
@Composable
fun ToastHost(toaster: Toaster, modifier: Modifier = Modifier) {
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
                .heightIn(min = 48.dp)
                .background(PbColors.popupBg, CircleShape)
                .border(1.dp, PbColors.popupBorder, CircleShape)
                .semantics { liveRegion = LiveRegionMode.Polite }
                .padding(start = 16.dp, end = if (shown.action != null) 4.dp else 16.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Text(shown.text, color = Color(0xFFE8ECF4), fontSize = 13.sp, modifier = Modifier.padding(vertical = 8.dp))
            val action = shown.action
            if (action != null) {
                // The touch target is 48 dp high; the tinted pill inside it keeps its look.
                Box(
                    Modifier
                        .heightIn(min = 48.dp)
                        .clickable(role = Role.Button) { toaster.runAction(shown) },
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        action.label,
                        color = PbColors.blue,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.SemiBold,
                        modifier = Modifier
                            .background(PbColors.blue.copy(alpha = 0.16f), CircleShape)
                            .padding(horizontal = 14.dp, vertical = 6.dp),
                    )
                }
            }
        }
    }
}
