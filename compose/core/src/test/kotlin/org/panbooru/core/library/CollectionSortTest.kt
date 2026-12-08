package org.panbooru.core.library

import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.DynamicTest
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.TestFactory
import org.panbooru.core.vectorFile

class CollectionSortTest {
    private val file = vectorFile("collectionsort")

    @Test
    fun sortsMatch() {
        assertEquals(file["sorts"]!!.jsonArray.strings(), COLLECTION_SORTS)
    }

    @TestFactory
    fun parse(): List<DynamicTest> {
        val cases = file["parse"]!!.jsonArray.map { it.jsonObject }
        assertEquals(22, cases.size)
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("parse #$i ${c["value"]}") {
                val value = if (c["absent"]!!.jsonPrimitive.boolean) null else c["value"]!!.jsonPrimitive.content
                val actual = c["fallback"]?.let { collectionSort(value, it.jsonPrimitive.content) } ?: collectionSort(value)
                assertEquals(c["result"]!!.jsonPrimitive.content, actual)
            }
        }
    }

    @TestFactory
    fun order(): List<DynamicTest> {
        val cases = file["order"]!!.jsonArray.map { it.jsonObject }
        assertEquals(61, cases.size)
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("order #$i ${c["sort"]} seed ${c["seed"]}") {
                val seed = when (val s = c["seed"]) {
                    null -> 0.0 // seedAbsent
                    is JsonNull -> Double.NaN
                    else -> s.jsonPrimitive.double
                }
                assertEquals(
                    c["result"]!!.jsonPrimitive.content,
                    collectionOrder(c["sort"]!!.jsonPrimitive.content, c["column"]!!.jsonPrimitive.content, seed),
                )
            }
        }
    }

    @Test
    fun defaultSeedIsZero() {
        assertTrue(collectionOrder("Random", "x").contains("+ 0) % 9973"))
    }
}
