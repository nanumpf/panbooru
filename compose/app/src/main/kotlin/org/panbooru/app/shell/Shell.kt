package org.panbooru.app.shell

import androidx.activity.compose.PredictiveBackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.material3.DrawerValue
import androidx.compose.material3.IconButton
import androidx.compose.material3.ModalDrawerSheet
import androidx.compose.material3.ModalNavigationDrawer
import androidx.compose.material3.NavigationDrawerItem
import androidx.compose.material3.NavigationDrawerItemDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.rememberDrawerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.panbooru.app.LocalBackend
import org.panbooru.app.Prefs
import org.panbooru.app.SearchBarPosition
import org.panbooru.app.explore.ExploreScreen
import org.panbooru.app.explore.ExploreViewModel
import org.panbooru.app.settings.SettingsScreen
import org.panbooru.app.viewer.ViewerScreen
import androidx.lifecycle.viewmodel.compose.viewModel
import org.panbooru.app.theme.MenuIcon
import org.panbooru.app.theme.PbColors

/**
 * One activity, edge to edge: a modal drawer, the screen stack of [AppNavigator] with predictive
 * back between screens, and a scrim behind the status bar. Back at the root is not handled here,
 * so Android previews going home.
 */
@Composable
fun Shell(navigator: AppNavigator = viewModel { AppNavigator() }) {
    val stack by navigator.stack.collectAsState()
    val drawer = rememberDrawerState(DrawerValue.Closed)
    val scope = rememberCoroutineScope()
    var backProgress by remember { mutableFloatStateOf(0f) }
    val openDrawer: () -> Unit = { scope.launch { drawer.open() } }
    val backend = LocalBackend.current
    val explore: ExploreViewModel = viewModel { ExploreViewModel(backend.gelbooru, backend.libraryState) }
    val toaster = remember { Toaster() }

    PredictiveBackHandler(enabled = stack.size > 1 && drawer.isClosed) { progress ->
        try {
            progress.collect { backProgress = it.progress }
            navigator.pop()
        } catch (e: CancellationException) {
            throw e
        } finally {
            backProgress = 0f
        }
    }

    ModalNavigationDrawer(
        drawerState = drawer,
        drawerContent = {
            ModalDrawerSheet(
                drawerState = drawer,
                drawerContainerColor = PbColors.popupBg,
                windowInsets = WindowInsets(0),
            ) {
                Column(Modifier.statusBarsPadding().padding(12.dp)) {
                    Text("Panbooru", color = PbColors.textMuted, modifier = Modifier.padding(16.dp))
                    for ((label, screen) in listOf("Explore" to Screen.Explore, "Settings" to Screen.Settings)) {
                        NavigationDrawerItem(
                            label = { Text(label) },
                            selected = stack.last() == screen,
                            onClick = {
                                navigator.navigateTo(screen)
                                scope.launch { drawer.close() }
                            },
                            colors = NavigationDrawerItemDefaults.colors(
                                unselectedContainerColor = Color.Transparent,
                                selectedContainerColor = PbColors.popupActive,
                            ),
                        )
                    }
                }
            }
        },
    ) {
        CompositionLocalProvider(LocalToaster provides toaster) {
            Box(Modifier.fillMaxSize().background(PbColors.background)) {
                // The root stays composed (its scroll position survives); the screen below the top
                // one is composed only while a back gesture previews it.
                val visible = buildList {
                    add(0)
                    if (backProgress > 0f && stack.size > 2) add(stack.size - 2)
                    if (stack.size > 1) add(stack.size - 1)
                }
                for (i in visible) {
                    val top = i == stack.size - 1 && stack.size > 1
                    Box(
                        Modifier.fillMaxSize().graphicsLayer {
                            if (top && backProgress > 0f) {
                                val scale = 1f - 0.1f * backProgress
                                scaleX = scale
                                scaleY = scale
                                translationX = size.width * 0.08f * backProgress
                                alpha = 1f - 0.3f * backProgress
                            }
                        }.then(if (stack[i] is Screen.Viewer) Modifier else Modifier.background(PbColors.background)),
                    ) {
                        ScreenContent(stack[i], navigator, explore, openDrawer)
                    }
                }
                Box(
                    Modifier.fillMaxWidth().windowInsetsTopHeight(WindowInsets.statusBars)
                        .background(Brush.verticalGradient(listOf(Color.Black.copy(alpha = 0.6f), Color.Transparent))),
                )
                // Above the bottom bar (Explore's search bar at the bottom).
                ToastHost(toaster, Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = TOAST_LIFT))
            }
        }
    }
}

/** Clears the bottom search bar (its height and margins). */
private val TOAST_LIFT = 76.dp

@Composable
private fun ScreenContent(screen: Screen, navigator: AppNavigator, explore: ExploreViewModel, openDrawer: () -> Unit) {
    when (screen) {
        Screen.Explore -> ExploreRoute(explore, navigator, openDrawer)
        is Screen.Viewer -> when (screen.list) {
            ListId.Explore -> ViewerScreen(
                start = screen.index,
                list = explore,
                onClose = { navigator.pop() },
                onTag = { tag ->
                    explore.submit(tag)
                    navigator.pop()
                },
                onViewed = explore::viewed,
            )
            // Favorites and albums open their viewers once their screens exist.
            ListId.Favorites, is ListId.Album -> LaunchedEffect(screen) { navigator.pop() }
        }
        Screen.Settings -> SettingsRoute(openDrawer)
    }
}

@Composable
private fun ExploreRoute(vm: ExploreViewModel, navigator: AppNavigator, openDrawer: () -> Unit) {
    val backend = LocalBackend.current
    val rowHeight by backend.prefs.rowHeight.collectAsStateWithLifecycle(Prefs.DEFAULT_ROW_HEIGHT)
    val position by backend.prefs.searchBarPosition.collectAsStateWithLifecycle(SearchBarPosition.Bottom)
    ExploreScreen(
        vm = vm,
        imageLoader = backend.imageLoader,
        rowHeight = rowHeight,
        position = position,
        onOpen = { navigator.push(Screen.Viewer(it, ListId.Explore)) },
        onOpenDrawer = openDrawer,
    )
}

@Composable
private fun SettingsRoute(openDrawer: () -> Unit) {
    val backend = LocalBackend.current
    val scope = rememberCoroutineScope()
    val rowHeight by backend.prefs.rowHeight.collectAsStateWithLifecycle(Prefs.DEFAULT_ROW_HEIGHT)
    val position by backend.prefs.searchBarPosition.collectAsStateWithLifecycle(SearchBarPosition.Bottom)
    val configured by produceState(false) { value = withContext(Dispatchers.IO) { backend.credentialsConfigured() } }
    SettingsScreen(
        source = backend.gelbooru,
        credentialsConfigured = configured,
        rowHeight = rowHeight,
        onRowHeight = { scope.launch { backend.prefs.setRowHeight(it) } },
        searchBarPosition = position,
        onSearchBarPosition = { scope.launch { backend.prefs.setSearchBarPosition(it) } },
        onOpenDrawer = openDrawer,
    )
}

@Composable
private fun PlaceholderScreen(title: String, openDrawer: () -> Unit) {
    Box(Modifier.fillMaxSize().statusBarsPadding()) {
        IconButton(onClick = openDrawer) { MenuIcon() }
        Text(title, modifier = Modifier.padding(start = 56.dp, top = 14.dp))
    }
}
