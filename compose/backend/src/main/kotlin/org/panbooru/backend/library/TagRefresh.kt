package org.panbooru.backend.library

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import org.panbooru.backend.Log
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult

// Port of tagrefresh.cpp with the cache half of SourceService::lookupTags.

private const val SOURCE = "gelbooru"
/** Names per lookup (SourceService::lookupTags caps one call at 500). */
private const val BATCH = 500
/** Cached categories younger than this are not asked for again. */
internal const val TAG_TTL_MS = 24L * 60 * 60 * 1000

private val refreshScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

/**
 * Keeps the category of every tag on saved posts fresh in `source_tags`: only names missing from
 * the cache or older than a day go upstream. Fire and forget: does nothing without Gelbooru
 * credentials, ignores failures (the last categories stay) and runs one pass at a time per
 * library. The refreshed categories show on the next page load. Returns the pass, or null when
 * one is already running.
 */
fun refreshSavedTags(library: Library, source: Source): Job? {
    if (!library.tagRefreshRunning.compareAndSet(false, true)) return null
    return refreshScope.launch {
        try {
            if (!source.hasCredentials()) return@launch
            val names = library.db.read { c -> c.savedTagNames(SOURCE) }
            for (batch in names.chunked(BATCH)) {
                val now = library.clock()
                val cached = library.db.read { c -> c.readCachedTags(SOURCE, batch) }.associateBy { it.name }
                val stale = batch.filter { name -> cached[name].let { it == null || now - it.fetchedAt > TAG_TTL_MS } }
                if (stale.isEmpty()) continue
                // A failed batch is skipped: categories are cosmetic and the last ones stay.
                val r = source.lookupTags(stale) as? SourceResult.Ok ?: continue
                val fresh = r.value.filter { it.name.isNotEmpty() }.map { TagCategory(it.name, it.category, it.count.toInt()) }
                if (fresh.isEmpty()) continue
                val at = library.clock()
                library.db.write { c -> c.refreshTagCategories(SOURCE, fresh, at) }
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            Log.redacted("panbooru", "Tag refresh failed: ${e.javaClass.simpleName}")
        } finally {
            library.tagRefreshRunning.set(false)
        }
    }
}
