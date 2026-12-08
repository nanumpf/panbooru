package org.panbooru.core

import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.DynamicTest
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.TestFactory

class JustifyTest {
    private val file = vectorFile("justify")

    private fun item(o: JsonObject) = JustifiedItem(
        o["id"]!!.jsonPrimitive.content,
        o["width"]!!.jsonPrimitive.double,
        o["height"]!!.jsonPrimitive.double,
    )

    @Test
    fun gapMatchesVectors() {
        assertEquals(file["gap"]!!.jsonPrimitive.double, THUMBNAIL_GAP)
    }

    @TestFactory
    fun cases() = file["cases"]!!.jsonArray.map { it.jsonObject }.map { case ->
        DynamicTest.dynamicTest(case["name"]!!.jsonPrimitive.content) {
            val items = case["items"]!!.jsonArray.map { item(it.jsonObject) }
            val expected = case["rows"]!!.jsonArray.map { row -> row.jsonArray.map { item(it.jsonObject) } }
            val actual = justifyRows(
                items,
                case["containerWidth"]!!.jsonPrimitive.double,
                case["targetHeight"]!!.jsonPrimitive.double,
            )
            assertEquals(expected.size, actual.size, "row count")
            expected.zip(actual).forEachIndexed { r, (e, a) ->
                assertEquals(e.map { it.id }, a.map { it.id }, "ids of row $r")
                e.zip(a).forEach { (ei, ai) ->
                    assertEquals(ei.width, ai.width, 1e-9, "width of ${ei.id}")
                    assertEquals(ei.height, ai.height, 1e-9, "height of ${ei.id}")
                }
            }
        }
    }
}
