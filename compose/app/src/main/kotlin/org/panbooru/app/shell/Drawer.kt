package org.panbooru.app.shell

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.DrawerState
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.IconButton
import androidx.compose.material3.ModalDrawerSheet
import androidx.compose.material3.NavigationDrawerItem
import androidx.compose.material3.NavigationDrawerItemDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import coil3.compose.AsyncImage
import org.panbooru.app.LocalBackend
import org.panbooru.app.library.imageKey
import org.panbooru.app.theme.AlbumIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.app.theme.SquircleShape
import org.panbooru.backend.library.Album
import org.panbooru.backend.library.AlbumSidebar

/** The fixed destinations, below the albums (Sidebar.qml's `destinations`, phone order). */
private val DESTINATIONS = listOf(
    "Favorites" to Screen.Favorites,
    "Albums" to Screen.Albums,
    "Saved searches" to Screen.SavedSearches,
    "Settings" to Screen.Settings,
)

/** Sidebar.qml's "ALBUMS" caption colour. */
private val CaptionColor = Color(0xFF6E7482)

private val CoverShape = SquircleShape(6.dp)

/**
 * The drawer (the sidebar in compact): "New search", the ALBUMS section (pinned albums, then the
 * temporary ones, each of those with a close button) and the destinations. [current] is the
 * screen on top. Choosing anything calls [onNavigate] or [onAlbum]; the caller closes the drawer.
 */
@Composable
fun DrawerContent(
    drawer: DrawerState,
    current: Screen,
    sidebar: AlbumSidebar?,
    onNewSearch: () -> Unit,
    onNavigate: (Screen) -> Unit,
    onAlbum: (String) -> Unit,
    onCloseAlbum: (String) -> Unit,
) {
    ModalDrawerSheet(drawerState = drawer, drawerContainerColor = PbColors.popupBg, windowInsets = WindowInsets(0)) {
        Column(
            Modifier
                .verticalScroll(rememberScrollState())
                .statusBarsPadding()
                .navigationBarsPadding()
                .padding(12.dp),
        ) {
            Text("Panbooru", color = PbColors.textMuted, modifier = Modifier.padding(16.dp))
            Item("New search", selected = current == Screen.Explore, onClick = onNewSearch, tag = "drawer-new-search")
            val albums = sidebar?.let { it.pinned + it.temporary }.orEmpty()
            if (albums.isNotEmpty()) {
                Text(
                    "ALBUMS",
                    color = CaptionColor,
                    fontSize = 10.sp,
                    fontWeight = FontWeight.SemiBold,
                    letterSpacing = 1.6.sp,
                    modifier = Modifier.padding(start = 16.dp, top = 16.dp, bottom = 6.dp),
                )
                for (album in albums) {
                    AlbumItem(album, current == Screen.Album(album.id), { onAlbum(album.id) }, { onCloseAlbum(album.id) })
                }
            }
            HorizontalDivider(color = PbColors.separator, modifier = Modifier.padding(vertical = 10.dp))
            for ((label, screen) in DESTINATIONS) {
                Item(label, selected = current == screen, onClick = { onNavigate(screen) }, tag = "drawer-${label.lowercase().replace(' ', '-')}")
            }
        }
    }
}

private val itemColors
    @Composable get() = NavigationDrawerItemDefaults.colors(
        unselectedContainerColor = Color.Transparent,
        selectedContainerColor = PbColors.popupActive,
    )

@Composable
private fun Item(label: String, selected: Boolean, onClick: () -> Unit, tag: String) {
    NavigationDrawerItem(
        label = { Text(label) },
        selected = selected,
        onClick = onClick,
        colors = itemColors,
        modifier = Modifier.testTag(tag),
    )
}

@Composable
private fun AlbumItem(album: Album, selected: Boolean, onClick: () -> Unit, onClose: () -> Unit) {
    NavigationDrawerItem(
        icon = { AlbumThumb(album) },
        label = { Text(album.name, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        selected = selected,
        onClick = onClick,
        badge = if (album.pinned) null else {
            {
                IconButton(onClick = onClose, modifier = Modifier.semantics { contentDescription = "Close album" }) {
                    Text("✕", color = PbColors.textMuted)
                }
            }
        },
        colors = itemColors,
        modifier = Modifier.testTag("drawer-album-${album.id}"),
    )
}

/** The album's primary face, small (NavRow's cover), or the album icon. */
@Composable
private fun AlbumThumb(album: Album) {
    val key = album.cover.faces.firstOrNull()?.imageKey()
    Box(Modifier.size(24.dp).clip(CoverShape), contentAlignment = Alignment.Center) {
        if (key == null) {
            AlbumIcon(PbColors.textMuted, size = 20.dp)
            return@Box
        }
        AsyncImage(
            model = key,
            contentDescription = null,
            imageLoader = LocalBackend.current.imageLoader,
            contentScale = ContentScale.Crop,
            modifier = Modifier.fillMaxSize().background(PbColors.tileBg),
        )
    }
}
