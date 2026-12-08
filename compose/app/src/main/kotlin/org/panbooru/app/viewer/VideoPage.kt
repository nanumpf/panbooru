package org.panbooru.app.viewer

import android.net.Uri
import androidx.annotation.OptIn
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.media3.common.MediaItem
import androidx.media3.common.Player
import androidx.media3.common.util.UnstableApi
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.ui.PlayerView
import coil3.ImageLoader
import coil3.compose.AsyncImage
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.media.MediaFiles
import org.panbooru.backend.source.MediaKey
import java.io.File
import java.io.IOException

private sealed interface VideoFile {
    data object Loading : VideoFile
    data class Ready(val file: File) : VideoFile
    data object Failed : VideoFile
}

/**
 * Plays the original from the media cache (fetched by [MediaFiles], never by URL here). Only the
 * [active] page holds a player; the others show the poster. Plays with sound and loops.
 */
@Composable
fun VideoPage(postId: String, active: Boolean, files: MediaFiles, imageLoader: ImageLoader, modifier: Modifier = Modifier) {
    val video by produceState<VideoFile>(VideoFile.Loading, postId, active) {
        if (!active && value == VideoFile.Loading) return@produceState
        value = try {
            VideoFile.Ready(files.get(MediaKey(postId, MediaKey.Variant.File)))
        } catch (_: IOException) {
            VideoFile.Failed
        }
    }
    Box(modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        val v = video
        if (active && v is VideoFile.Ready) {
            Player(v.file)
        } else {
            AsyncImage(
                model = MediaKey(postId, MediaKey.Variant.Preview),
                contentDescription = "Post $postId",
                imageLoader = imageLoader,
                contentScale = ContentScale.Fit,
                modifier = Modifier.fillMaxSize(),
            )
            when {
                v == VideoFile.Failed -> Text("The video could not be loaded", color = PbColors.red)
                active -> CircularProgressIndicator(Modifier.size(32.dp), color = PbColors.text, strokeWidth = 2.5.dp)
            }
        }
    }
}

@OptIn(UnstableApi::class)
@Composable
private fun Player(file: File) {
    val context = LocalContext.current
    val player = remember(file) {
        ExoPlayer.Builder(context).build().apply {
            setMediaItem(MediaItem.fromUri(Uri.fromFile(file)))
            repeatMode = Player.REPEAT_MODE_ONE
            playWhenReady = true
            prepare()
        }
    }
    DisposableEffect(player) { onDispose { player.release() } }
    AndroidView(
        factory = { PlayerView(it).apply { this.player = player; setShowBuffering(PlayerView.SHOW_BUFFERING_WHEN_PLAYING) } },
        update = { it.player = player },
        modifier = Modifier.fillMaxSize(),
    )
}
