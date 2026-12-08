package org.panbooru.core.library

import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import org.panbooru.core.vectorFile
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonPrimitive

class CoverSelectTest {
    private val red = Rgb(255, 0, 0)

    @Test
    fun constantsMatchVectors() {
        val v = vectorFile("cover")
        assertEquals(v["borderFraction"]!!.jsonPrimitive.double, BORDER_FRACTION)
        assertEquals(v["stopDistance"]!!.jsonPrimitive.double, STOP_DISTANCE)
    }

    @Test
    fun distanceIsEuclidean() {
        assertEquals(5.0, rgbDistance(Rgb(0, 0, 0), Rgb(3, 4, 0)))
        assertEquals(0.0, rgbDistance(red, red))
    }

    @Test
    fun picksThreeNearestAndKeepsTiesInInputOrder() {
        val others = listOf(
            Scored("far", Rgb(0, 0, 255)),
            Scored("tie-a", Rgb(255, 100, 0)),
            Scored("tie-b", Rgb(255, 0, 100)),
            Scored("near", Rgb(255, 50, 0)),
            Scored("tie-c", Rgb(255, 100, 0)),
        )
        val m = selectSupports(red, others)
        assertEquals(listOf("near", "tie-a", "tie-b"), m.supports.map { it.id })
        assertEquals(50.0, m.supports[0].distance)
        assertFalse(m.stopped)
    }

    @Test
    fun stoppedWithFewerThanFourImages() {
        val m = selectSupports(red, listOf(Scored("a", Rgb(0, 255, 0)), Scored("b", Rgb(0, 0, 255))))
        assertEquals(2, m.supports.size)
        assertTrue(m.stopped)
        val none = selectSupports(red, emptyList())
        assertTrue(none.supports.isEmpty())
        assertTrue(none.stopped)
    }

    @Test
    fun stoppedWhenEverySupportIsWithinThirty() {
        val close = listOf(
            Scored("a", Rgb(255, 30, 0)), // exactly 30
            Scored("b", Rgb(255, 0, 10)),
            Scored("c", Rgb(240, 0, 0)),
            Scored("d", Rgb(0, 0, 0)),
        )
        assertTrue(selectSupports(red, close).stopped)
        val one = close.toMutableList().also { it[0] = Scored("a", Rgb(255, 31, 0)) }
        assertFalse(selectSupports(red, one).stopped)
    }
}
