package org.panbooru.app

import android.content.Context
import android.content.pm.ApplicationInfo
import androidx.compose.runtime.staticCompositionLocalOf
import coil3.ImageLoader
import coil3.gif.AnimatedImageDecoder
import coil3.util.DebugLogger
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import org.panbooru.backend.Log
import org.panbooru.backend.SecretKeys
import org.panbooru.backend.SecretVault
import org.panbooru.backend.library.CoverWorker
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryPaths
import org.panbooru.backend.library.MediaCoverImages
import org.panbooru.backend.media.DerivativeCache
import org.panbooru.backend.media.ItemMedia
import org.panbooru.backend.media.ItemMediaKey
import org.panbooru.backend.media.MediaFiles
import org.panbooru.backend.media.addItemMedia
import org.panbooru.backend.media.addPanbooruMedia
import org.panbooru.backend.net.SafeClient
import org.panbooru.backend.source.GelbooruClient
import org.panbooru.backend.source.MediaKey
import org.panbooru.store.Database
import org.panbooru.store.OpenResult
import java.io.File
import java.io.IOException

/** The library as the UI sees it while it opens off the main thread. */
sealed interface LibraryState {
    data object Opening : LibraryState
    /** [covers] refreshes saved-search covers from results the UI has fetched (null in tests that build their own state). */
    data class Ready(val library: Library, val covers: CoverWorker? = null) : LibraryState
    /** [message] is shown where the library's actions would be. */
    data class Failed(val message: String) : LibraryState
}

/**
 * Everything in-process the UI talks to. Built once in [PanbooruApp]; screens get it via [LocalBackend].
 * [safe] is the only way out to the network (tests pass one that refuses every host).
 */
class Backend(context: Context, dataDir: File = context.filesDir, val safe: SafeClient = SafeClient()) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    val secrets = SecretVault(context)
    val gelbooru = GelbooruClient(safe, secrets)
    val cache = DerivativeCache(File(context.cacheDir, "derivatives"))
    val prefs = Prefs(context)
    val media = MediaFiles(gelbooru, safe, cache)

    private val libraryFlow = MutableStateFlow<LibraryState>(LibraryState.Opening)
    val libraryState: StateFlow<LibraryState> = libraryFlow.asStateFlow()
    private val itemMedia = MutableStateFlow<ItemMedia?>(null)

    val imageLoader: ImageLoader = ImageLoader.Builder(context)
        .components {
            addPanbooruMedia(media)
            addItemMedia { itemMedia() }
            add(AnimatedImageDecoder.Factory())
        }
        .apply { if (context.applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE != 0) logger(DebugLogger()) }
        .build()

    init {
        scope.launch { libraryFlow.value = openLibrary(LibraryPaths(dataDir)) }
    }

    private suspend fun openLibrary(paths: LibraryPaths): LibraryState = try {
        when (val opened = Database.open(paths.database)) {
            is OpenResult.Failed -> {
                opened.cause?.let { Log.redacted("panbooru", "Library could not be opened: $it") }
                LibraryState.Failed(opened.message)
            }
            is OpenResult.Ok -> {
                val library = Library(opened.db, paths)
                // Removals whose hold ended while the app was closed go now, with their files.
                library.expireRemovals()
                val items = ItemMedia(library, media)
                val covers = CoverWorker(library, MediaCoverImages(items, media, paths))
                itemMedia.value = items
                LibraryState.Ready(library, covers)
            }
        }
    } catch (e: Exception) {
        Log.redacted("panbooru", "Library could not be opened: ${e.javaClass.simpleName}")
        LibraryState.Failed(Database.OPEN_FAILED)
    }

    /** Suspends until the library has opened; throws [IOException] when it failed to. */
    private suspend fun itemMedia(): ItemMedia {
        libraryState.first { it !is LibraryState.Opening }
        return itemMedia.value ?: throw IOException("library unavailable")
    }

    /** The file behind a [MediaKey] or an [ItemMediaKey] (a video to play). Throws [IOException]. */
    suspend fun mediaFile(key: Any): File = when (key) {
        is MediaKey -> media.get(key)
        is ItemMediaKey -> itemMedia().get(key)
        else -> throw IOException("unknown media")
    }

    /** Reads the Keystore: call off the main thread. */
    fun credentialsConfigured(): Boolean =
        !secrets.get(SecretKeys.USER_ID).isNullOrEmpty() && !secrets.get(SecretKeys.API_KEY).isNullOrEmpty()
}

val LocalBackend = staticCompositionLocalOf<Backend> { error("No Backend provided") }
