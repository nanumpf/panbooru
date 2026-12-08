package org.panbooru.app.shell

import androidx.activity.compose.PredictiveBackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.material3.DrawerValue
import androidx.compose.material3.IconButton
import androidx.compose.material3.ModalNavigationDrawer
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
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.Prefs
import org.panbooru.app.SearchBarPosition
import org.panbooru.app.explore.ExploreScreen
import org.panbooru.app.explore.ExploreViewModel
import org.panbooru.app.library.AlbumScreen
import org.panbooru.app.library.AlbumsScreen
import org.panbooru.app.library.CollectionModels
import org.panbooru.app.library.CollectionScreen
import org.panbooru.app.library.CollectionViewModel
import org.panbooru.app.library.SavedSearchesScreen
import org.panbooru.app.library.ScreenTitle
import org.panbooru.app.library.ScreenTopBar
import org.panbooru.app.library.rememberLibraryValue
import org.panbooru.app.settings.SettingsScreen
import org.panbooru.app.theme.MenuIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.app.viewer.ViewerScreen
import org.panbooru.backend.library.AlbumSidebar
import org.panbooru.backend.library.ChangeKind
import org.panbooru.backend.library.LibraryResult

/**
 * One activity, edge to edge: a modal drawer, the screen stack of [AppNavigator] with predictive
 * back between screens, and a scrim behind the status bar. Back at the root is not handled here,
 * so Android previews going home.
 */
@Composable
fun Shell(
    navigator: AppNavigator = viewModel { AppNavigator() },
    explore: ExploreViewModel = LocalBackend.current.let { backend -> viewModel { ExploreViewModel(backend.gelbooru, backend.libraryState) } },
) {
    val stack by navigator.stack.collectAsState()
    val drawer = rememberDrawerState(DrawerValue.Closed)
    val scope = rememberCoroutineScope()
    var backProgress by remember { mutableFloatStateOf(0f) }
    val openDrawer: () -> Unit = { scope.launch { drawer.open() } }
    val backend = LocalBackend.current
    val toaster = navigator.toaster
    val collections: CollectionModels = viewModel {
        CollectionModels { list -> CollectionViewModel(list, backend.libraryState, backend.gelbooru) }
    }
    // A collection's model lives while the stack names its list.
    LaunchedEffect(stack) { collections.retain(stack.mapNotNull { it.listId }.toSet()) }
    // A failed read shows no albums here; the Albums screen says why.
    val sidebar by rememberLibraryValue(setOf(ChangeKind.Albums)) {
        (it.listAlbums() as? LibraryResult.Ok)?.value?.sidebar ?: AlbumSidebar(emptyList(), emptyList())
    }
    val libraryState by backend.libraryState.collectAsStateWithLifecycle()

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

    fun choose(action: () -> Unit) {
        action()
        scope.launch { drawer.close() }
    }

    ModalNavigationDrawer(
        drawerState = drawer,
        drawerContent = {
            DrawerContent(
                drawer = drawer,
                current = stack.last(),
                sidebar = sidebar,
                onNewSearch = {
                    choose {
                        navigator.navigateTo(Screen.Explore)
                        explore.submit("")
                    }
                },
                onNavigate = { screen -> choose { navigator.navigateTo(screen) } },
                onAlbum = { id -> choose { navigator.open(Screen.Album(id)) } },
                onCloseAlbum = { id ->
                    val library = (libraryState as? LibraryState.Ready)?.library
                    if (library != null) {
                        scope.launch { library.closeTemporaryAlbum(id) }
                        navigator.remove(Screen.Album(id))
                    }
                },
            )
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
                        }.then(if (stack[i] is Screen.Viewer) Modifier else Modifier.background(PbColors.background))
                            // A covered screen is out of reach of touch, so of accessibility too.
                            .then(if (i < stack.size - 1) Modifier.clearAndSetSemantics {} else Modifier),
                    ) {
                        ScreenContent(stack[i], navigator, explore, collections, openDrawer)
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
private fun ScreenContent(
    screen: Screen,
    navigator: AppNavigator,
    explore: ExploreViewModel,
    collections: CollectionModels,
    openDrawer: () -> Unit,
) {
    when (screen) {
        Screen.Explore -> ExploreRoute(explore, navigator, openDrawer)
        is Screen.Viewer -> when (val list = screen.list) {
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
            else -> {
                val vm = collections.get(list)
                ViewerScreen(
                    start = screen.index,
                    list = vm,
                    onClose = { navigator.pop() },
                    onTag = { tag ->
                        vm.submit(tag)
                        navigator.pop()
                    },
                    onViewed = vm::viewed,
                    closeWhenEmpty = true,
                )
            }
        }
        Screen.Favorites -> CollectionRoute(collections.get(ListId.Favorites), navigator) {
            ScreenTopBar(leading = { IconButton(onClick = openDrawer) { MenuIcon() } }, title = { ScreenTitle("Favorites") })
        }
        Screen.Albums -> AlbumsScreen(onOpenDrawer = openDrawer, onOpenAlbum = { navigator.open(Screen.Album(it)) })
        is Screen.Album -> {
            val backend = LocalBackend.current
            val rowHeight by backend.prefs.rowHeight.collectAsStateWithLifecycle(Prefs.DEFAULT_ROW_HEIGHT)
            val list = ListId.Album(screen.id)
            AlbumScreen(
                vm = collections.get(list),
                imageLoader = backend.imageLoader,
                rowHeight = rowHeight,
                onOpen = { navigator.push(Screen.Viewer(it, list)) },
                onBack = { navigator.pop() },
                onGone = { navigator.remove(screen) },
                onBackToAlbums = { navigator.navigateTo(Screen.Albums) },
            )
        }
        Screen.SavedSearches -> SavedSearchesScreen(
            source = explore.source,
            onOpenDrawer = openDrawer,
            onOpen = { saved ->
                navigator.navigateTo(Screen.Explore)
                explore.openSaved(saved)
            },
        )
        Screen.Settings -> SettingsRoute(openDrawer)
    }
}

@Composable
private fun CollectionRoute(vm: CollectionViewModel, navigator: AppNavigator, topBar: @Composable () -> Unit) {
    val backend = LocalBackend.current
    val rowHeight by backend.prefs.rowHeight.collectAsStateWithLifecycle(Prefs.DEFAULT_ROW_HEIGHT)
    CollectionScreen(
        vm = vm,
        imageLoader = backend.imageLoader,
        rowHeight = rowHeight,
        onOpen = { navigator.push(Screen.Viewer(it, vm.list)) },
        topBar = topBar,
    )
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
