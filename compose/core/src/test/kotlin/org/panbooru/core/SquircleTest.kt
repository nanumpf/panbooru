package org.panbooru.core

import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.DynamicTest
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.TestFactory

class SquircleTest {
    private val file = vectorFile("squircle")

    private fun JsonObject.num(key: String): Double? =
        this[key]?.takeIf { it !is JsonNull }?.jsonPrimitive?.double

    @Test
    fun radiusMatchesVectors() = assertEquals(file["squircleRadius"]!!.jsonPrimitive.double, SQUIRCLE_RADIUS)

    @TestFactory
    fun cases() = file["cases"]!!.jsonArray.mapIndexed { i, element ->
        val c = element.jsonObject
        val op = c["op"]!!.jsonPrimitive.content
        DynamicTest.dynamicTest("$i $op ${c.num("width")}x${c.num("height")}") {
            val w = c.num("width")!!
            val h = c.num("height")!!
            val r = c.num("radius") ?: SQUIRCLE_RADIUS
            val actual = when (op) {
                "squirclePath" -> squirclePath(w, h, r, c.num("ox") ?: 0.0, c.num("oy") ?: 0.0)
                "favoriteOutline" -> favoriteOutline(w, h, r)
                "selectionOutline" -> selectionOutline(w, h, c.num("stroke") ?: 3.0, r)
                else -> error("unknown op $op")
            }
            assertEquals(c["result"]!!.jsonPrimitive.content, actual)
        }
    }
}
