package org.panbooru.backend.media

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class DerivativeCacheTest {
    @get:Rule val tmp = TemporaryFolder()

    @Test
    fun storesUnderRecipeAndId() {
        val cache = DerivativeCache(tmp.root)
        val file = cache.put("thumb", "123", "jpg", byteArrayOf(1, 2, 3))!!
        assertEquals("thumb/123.jpg", file.relativeTo(tmp.root).path)
        assertArrayEquals(byteArrayOf(1, 2, 3), cache.get("thumb", "123")!!.readBytes())
        assertNull(cache.get("display", "123"))
    }

    @Test
    fun evictsLeastRecentlyUsed() {
        val cache = DerivativeCache(tmp.root, maxBytes = 250)
        cache.put("thumb", "1", "jpg", ByteArray(100))!!.setLastModified(1_000)
        cache.put("thumb", "2", "jpg", ByteArray(100))!!.setLastModified(2_000)
        cache.get("thumb", "1")!!.setLastModified(3_000) // 1 used more recently than 2
        cache.put("thumb", "3", "jpg", ByteArray(100))
        assertNotNull(cache.get("thumb", "1"))
        assertNull(cache.get("thumb", "2"))
        assertNotNull(cache.get("thumb", "3"))
    }

    @Test
    fun unsafeIdsAreNotCached() {
        val cache = DerivativeCache(tmp.root)
        assertNull(cache.put("thumb", "../x", "jpg", byteArrayOf(1)))
        assertNull(cache.get("thumb", "../x"))
    }
}
