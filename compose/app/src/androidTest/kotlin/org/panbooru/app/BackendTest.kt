package org.panbooru.app

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import coil3.request.ErrorResult
import coil3.request.ImageRequest
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.panbooru.backend.media.ItemMediaKey
import org.panbooru.backend.source.MediaKey
import java.io.IOException

@RunWith(AndroidJUnit4::class)
class BackendTest {
    /** The loader must route MediaKey and ItemMediaKey to their fetchers (and still decode GIFs). */
    @Test
    fun imageLoaderHandlesMediaKeys() = runBlocking {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val backend = (context.applicationContext as PanbooruApp).backend
        for (key in listOf(MediaKey("unknown", MediaKey.Variant.Preview), ItemMediaKey("unknown", MediaKey.Variant.Preview))) {
            val result = backend.imageLoader.execute(ImageRequest.Builder(context).data(key).build())
            val error = (result as ErrorResult).throwable
            // Reaching the media fetchers gives "unknown media"; a missing fetcher gives IllegalStateException.
            assertTrue("$key: $error", error is IOException && error.message == "unknown media")
        }
    }
}
