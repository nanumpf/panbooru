package org.panbooru.core.library

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.DynamicTest
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.TestFactory
import org.panbooru.core.vectorFile

class CollectionInputTest {
    private val cover = vectorFile("cover")

    @Test
    fun limits() {
        assertEquals(2000, QUERY_LIMIT)
        assertEquals(2000, NAME_LIMIT)
        assertEquals(80, ALBUM_NAME_LIMIT)
    }

    @TestFactory
    fun appliedSearch(): List<DynamicTest> {
        val cases = cover["appliedCases"]!!.jsonArray.map { it.jsonObject }
        assertEquals(37, cases.size)
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("applied #$i") {
                val expected = c["result"]!!.jsonObject
                val actual = readAppliedSearch(c["body"])
                if (!expected["ok"]!!.jsonPrimitive.boolean) {
                    assertTrue(actual is AppliedParse.Invalid, "expected invalid for ${c["body"].toString().take(200)}")
                    assertEquals(expected["message"]!!.jsonPrimitive.content, (actual as AppliedParse.Invalid).message)
                    return@dynamicTest
                }
                assertTrue(actual is AppliedParse.Ok, "expected ok for ${c["body"].toString().take(200)}")
                val a = (actual as AppliedParse.Ok).applied
                val e = expected["applied"]!!.jsonObject
                assertEquals(e["query"]!!.jsonPrimitive.content, a.query)
                assertEquals(e["rating"]!!.jsonArray.strings(), a.rating)
                assertEquals(e["media"]!!.jsonArray.strings(), a.media)
                assertEquals(e["sort"]!!.jsonPrimitive.content, a.sort)
                assertEquals(e["postedFrom"]!!.jsonPrimitive.content, a.postedFrom)
                assertEquals(e["postedTo"]!!.jsonPrimitive.content, a.postedTo)
            }
        }
    }

    @TestFactory
    fun coverSlots(): List<DynamicTest> {
        val cases = cover["slotCases"]!!.jsonArray.map { it.jsonObject }
        assertEquals(20, cases.size)
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("slots #$i") {
                val actual = parseCoverSlots(c["input"])
                val expected = c["result"]
                if (expected is JsonArray) {
                    assertEquals(
                        expected.map { (it as? JsonPrimitive)?.takeIf { p -> p !is JsonNull }?.content },
                        actual,
                    )
                } else {
                    assertEquals(null, actual)
                }
            }
        }
    }

    @TestFactory
    fun savedSearchTypes(): List<DynamicTest> {
        val cases = cover["typeCases"]!!.jsonArray.map { it.jsonObject }
        assertEquals(8, cases.size)
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("type #$i ${c["value"]}") {
                val result = readSavedSearchType(c["value"], c["absent"]!!.jsonPrimitive.boolean)
                val expected = c["result"]!!.jsonObject
                assertEquals(expected["ok"]!!.jsonPrimitive.boolean, result.ok)
                if (result.ok) assertEquals((expected["type"] as? JsonPrimitive)?.contentOrNullIfJsonNull(), result.type)
            }
        }
    }

    @TestFactory
    fun savedSearchNames(): List<DynamicTest> {
        val cases = cover["nameCases"]!!.jsonArray.map { it.jsonObject }
        assertEquals(9, cases.size)
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("name #$i") {
                val result = readSavedSearchName(c["value"], c["absent"]!!.jsonPrimitive.boolean)
                val expected = c["result"]!!.jsonObject
                assertEquals(expected["ok"]!!.jsonPrimitive.boolean, result.ok)
                if (result.ok) assertEquals((expected["name"] as? JsonPrimitive)?.contentOrNullIfJsonNull(), result.name)
            }
        }
    }

    @TestFactory
    fun labels(): List<DynamicTest> {
        val cases = cover["labels"]!!.jsonArray.map { it.jsonObject }
        assertEquals(3, cases.size)
        return cases.map { c ->
            DynamicTest.dynamicTest("label ${c["type"]}") {
                assertEquals(c["label"]!!.jsonPrimitive.content, bookmarkLabel(c["type"]!!.jsonPrimitive.content))
            }
        }
    }

    @Test
    fun bookmarkLabelFallsBackToSearch() {
        assertEquals("Save search", bookmarkLabel("anything"))
    }

    @Test
    fun storedListsFallBackToAll() {
        assertEquals(RATING_CHOICES, readStoredList("not json", RATING_CHOICES))
        assertEquals(RATING_CHOICES, readStoredList("{}", RATING_CHOICES))
        assertEquals(RATING_CHOICES, readStoredList("[\"nope\"]", RATING_CHOICES))
        assertEquals(RATING_CHOICES, readStoredList("[]", RATING_CHOICES))
        assertEquals(listOf("General", "Explicit"), readStoredList("[\"explicit\",\"General\"]", RATING_CHOICES))
    }

    private fun JsonPrimitive.contentOrNullIfJsonNull(): String? = if (this is JsonNull) null else content
}
