package org.panbooru.app

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import coil3.request.ErrorResult
import coil3.request.ImageRequest
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.panbooru.backend.source.MediaKey
import java.io.IOException

@RunWith(AndroidJUnit4::class)
class BackendTest {
    /** The loader must route MediaKey to the media fetcher (and still decode GIFs). */
    @Test
    fun imageLoaderHandlesMediaKeys() = runBlocking {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val backend = Backend(context)
        val result = backend.imageLoader.execute(
            ImageRequest.Builder(context).data(MediaKey("unknown", MediaKey.Variant.Preview)).build(),
        )
        val error = (result as ErrorResult).throwable
        // Reaching MediaFiles gives "unknown media"; a missing fetcher gives IllegalStateException.
        assertTrue(error.toString(), error is IOException && error.message == "unknown media")
    }
}
