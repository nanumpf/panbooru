package org.panbooru.app

import android.content.Context
import android.content.pm.ApplicationInfo
import coil3.util.DebugLogger
import androidx.compose.runtime.staticCompositionLocalOf
import coil3.ImageLoader
import org.panbooru.backend.SecretKeys
import org.panbooru.backend.SecretVault
import coil3.gif.AnimatedImageDecoder
import org.panbooru.backend.media.DerivativeCache
import org.panbooru.backend.media.MediaFiles
import org.panbooru.backend.media.addPanbooruMedia
import org.panbooru.backend.net.SafeClient
import org.panbooru.backend.source.GelbooruClient
import java.io.File

/** Everything in-process the UI talks to. Built once in [PanbooruApp]; screens get it via [LocalBackend]. */
class Backend(context: Context) {
    val safe = SafeClient()
    val secrets = SecretVault(context)
    val gelbooru = GelbooruClient(safe, secrets)
    val cache = DerivativeCache(File(context.cacheDir, "derivatives"))
    val prefs = Prefs(context)
    val media = MediaFiles(gelbooru, safe, cache)
    val imageLoader: ImageLoader = ImageLoader.Builder(context)
        .components {
            addPanbooruMedia(media)
            add(AnimatedImageDecoder.Factory())
        }
        .apply { if (context.applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE != 0) logger(DebugLogger()) }
        .build()

    /** Reads the Keystore: call off the main thread. */
    fun credentialsConfigured(): Boolean =
        !secrets.get(SecretKeys.USER_ID).isNullOrEmpty() && !secrets.get(SecretKeys.API_KEY).isNullOrEmpty()
}

val LocalBackend = staticCompositionLocalOf<Backend> { error("No Backend provided") }
