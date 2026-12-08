package org.panbooru.core.library

import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.DynamicTest
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.TestFactory
import org.panbooru.core.vectorFile

class SaveHashTest {
    private val library = vectorFile("library")

    private fun metadataFrom(o: JsonObject): PostMetadata {
        fun text(key: String) = (o[key] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: ""
        fun number(key: String): Double? = (o[key] as? JsonPrimitive)?.takeIf { it !is JsonNull }?.double
        return PostMetadata(
            source = text("source"),
            remoteId = text("remoteId"),
            tags = o["tags"]?.jsonArray?.strings() ?: emptyList(),
            width = number("width") ?: 0.0,
            height = number("height") ?: 0.0,
            fileUrl = text("fileUrl"),
            previewUrl = text("previewUrl"),
            rating = text("rating"),
            score = number("score"),
            fileSize = number("fileSize"),
            postedAt = number("postedAt"),
        )
    }

    @Test
    fun hashVersion() {
        assertEquals(library["hashVersion"]!!.jsonPrimitive.double.toInt(), HASH_VERSION)
    }

    @TestFactory
    fun canonicalUrlsAndHashes(): List<DynamicTest> {
        val cases = library["hashes"]!!.jsonArray.map { it.jsonObject }
        assertEquals(40, cases.size)
        return cases.mapIndexed { i, c ->
            val m = metadataFrom(c["metadata"]!!.jsonObject)
            DynamicTest.dynamicTest("hashes #$i ${m.fileUrl}") {
                assertEquals(c["canonical"]!!.jsonPrimitive.content, canonicalFileUrl(m.fileUrl))
                assertEquals(c["hash"]!!.jsonPrimitive.content, metadataHash(m))
            }
        }
    }

    @TestFactory
    fun snapshots(): List<DynamicTest> {
        // The `enrich` cases exercise the SQL save path (store tests), not these pure functions.
        val cases = library["snapshots"]!!.jsonArray.map { it.jsonObject }
            .filter { it["enrich"]?.jsonPrimitive?.boolean != true }
        assertTrue(cases.size >= 9, "ran ${cases.size} cases")
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("snapshots #$i") {
                var m = metadataFrom(c["metadata"]!!.jsonObject)
                val nonFinite = c["nonFinite"]!!.jsonObject
                if (nonFinite["score"]!!.jsonPrimitive.boolean) m = m.copy(score = Double.NaN)
                if (nonFinite["postedAt"]!!.jsonPrimitive.boolean) m = m.copy(postedAt = Double.POSITIVE_INFINITY)
                assertEquals(c["snapshot"]!!.jsonPrimitive.content, snapshotJson(m))
                assertEquals(c["hash"]!!.jsonPrimitive.content, metadataHash(m))
            }
        }
    }

    private fun valid() = PostMetadata(
        remoteId = "1", tags = listOf("a"), width = 1.0, height = 2.0,
        fileUrl = "https://img4.gelbooru.com/images/aa/bb/x.jpg",
    )

    @Test
    fun validMetadataRules() {
        assertTrue(validMetadata(valid()))
        assertFalse(validMetadata(valid().copy(remoteId = "")))
        assertFalse(validMetadata(valid().copy(source = "")))
        assertFalse(validMetadata(valid().copy(width = Double.NaN)))
        assertFalse(validMetadata(valid().copy(height = Double.POSITIVE_INFINITY)))
        assertFalse(validMetadata(valid().copy(fileUrl = "ftp://x/y")))
        assertFalse(validMetadata(valid().copy(fileUrl = "not a url")))
        assertFalse(validMetadata(valid().copy(fileUrl = "https://")))
    }

    @Test
    fun canonicalRejectsOddInput() {
        assertEquals("", canonicalFileUrl(""))
        assertEquals("", canonicalFileUrl("https://img4.gelbooru.com:99999/a"))
        assertEquals("https://img4.gelbooru.com/a/b", canonicalFileUrl("https://img4.gelbooru.com/a/\tb"))
        assertEquals("https://xn--bcher-kva.example/", canonicalFileUrl("https://bücher.example"))
    }

    @Test
    fun optionalFieldsAreSkippedWhenAbsent() {
        val text = snapshotJson(valid().copy(previewUrl = " https://img4.gelbooru.com/images/aa/bb/p.jpg ", fileSize = -1.0))
        assertEquals(
            "{\"source\":\"gelbooru\",\"remoteId\":\"1\",\"tags\":[\"a\"],\"width\":1,\"height\":2," +
                "\"fileUrl\":\"https://img4.gelbooru.com/images/aa/bb/x.jpg\"," +
                "\"previewUrl\":\"https://img4.gelbooru.com/images/aa/bb/p.jpg\"}",
            text,
        )
    }
}
