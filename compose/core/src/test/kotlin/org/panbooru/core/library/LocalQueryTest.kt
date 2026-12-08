package org.panbooru.core.library

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.int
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

internal fun JsonArray.strings(): List<String> = map { it.jsonPrimitive.content }

class LocalQueryTest {
    private val library = vectorFile("library")

    @Test
    fun ratingOrderIsFixed() {
        assertEquals(listOf("general", "sensitive", "questionable", "explicit"), RATING_ORDER)
    }

    @TestFactory
    fun ratingTags(): List<DynamicTest> {
        val cases = library["ratings"]!!.jsonArray.map { it.jsonObject }
        assertTrue(cases.isNotEmpty())
        return cases.mapIndexed { i, c ->
            DynamicTest.dynamicTest("ratings #$i ${c["selected"]}") {
                val selected = c["selected"]!!.jsonArray.strings()
                assertEquals(c["result"]!!.jsonPrimitive.content, compileRatingTags(selected))
            }
        }
    }

    /** Legacy vectors know no OR groups, wildcards or the new meta-tags; those are covered below. */
    private fun usesNativeSyntax(query: String): Boolean {
        if (query.any { it == '{' || it == '}' || it == '~' || it == '*' }) return true
        return splitQuery(query).any { token ->
            val name = token.removePrefix("-")
            val colon = name.indexOf(':')
            colon > 0 && name.substring(0, colon).lowercase() in listOf("rating", "score", "width", "height", "id", "md5")
        }
    }

    @TestFactory
    fun legacyMatches(): List<DynamicTest> {
        val m = library["matches"]!!.jsonObject
        val posts = m["posts"]!!.jsonArray.map {
            val o = it.jsonObject
            MatchCandidate(o["tags"]!!.jsonArray.strings(), (o["rating"] as? JsonPrimitive)?.takeIf { r -> r.isString }?.content ?: "")
        }
        val cases = m["cases"]!!.jsonArray.map { it.jsonObject }
            .filter { !usesNativeSyntax(it["query"]!!.jsonPrimitive.content) }
        assertTrue(cases.size > 10, "ran ${cases.size} cases")
        return cases.map { c ->
            val query = c["query"]!!.jsonPrimitive.content
            DynamicTest.dynamicTest("query '$query' ratings ${c["ratings"]}") {
                val out = matchSavedPosts(posts, query, c["ratings"]!!.jsonArray.strings())
                assertEquals(c["indexes"]!!.jsonArray.map { it.jsonPrimitive.int }, out.indexes)
                val legacy = c["explanation"]!!.jsonPrimitive.content
                assertEquals(if (legacy.isEmpty()) "" else unsupportedExplanation(), out.explanation)
            }
        }
    }

    // ---- ports of tests/tst_localquery.cpp ----

    private fun posts() = listOf(
        MatchCandidate(listOf("solo", "1girl", "blue_hair"), "general"), // 0
        MatchCandidate(listOf("solo", "1boy"), "general"), // 1
        MatchCandidate(listOf("2girls", "blue_hair"), "explicit"), // 2
        MatchCandidate(listOf("1girl", "red_hair", "smile"), "sensitive"), // 3
        MatchCandidate(listOf("landscape"), "general"), // 4
    )

    private fun match(query: String, ratings: List<String> = emptyList()) =
        matchSavedPosts(posts(), query, ratings).indexes

    @Test
    fun groupMatchesAnyTerm() {
        assertEquals(listOf(1, 2), match("{1boy ~ 2girls}"))
        assertEquals(listOf(1, 2, 4), match("{1boy ~ 2girls ~ landscape}"))
        assertEquals(listOf(1, 2), match("{ 1boy ~ 2girls }"))
        assertEquals(listOf(1, 2), match("{1boy ~2girls}"))
        assertEquals(listOf(0, 1), match("{solo}"))
    }

    @Test
    fun groupsCombineWithAnd() {
        assertEquals(listOf(0, 2), match("blue_hair {solo ~ 2girls}"))
        assertEquals(listOf(0, 3), match("{1girl ~ 1boy} {blue_hair ~ smile}"))
        assertEquals(listOf(3), match("{1girl ~ 1boy} -solo"))
    }

    @Test
    fun negatedTermsInGroups() {
        assertEquals(listOf(0, 2, 3, 4), match("{blue_hair ~ -solo}"))
    }

    @Test
    fun looseTildeTermsFormOneGroup() {
        assertEquals(listOf(1, 2), match("~1boy ~2girls"))
        assertEquals(listOf(0, 1), match("solo ~1boy ~blue_hair"))
        assertEquals(listOf(4), match("~landscape"))
    }

    @Test
    fun ratingsStillApply() {
        assertEquals(listOf(1), match("{1boy ~ 2girls}", listOf("general")))
    }

    @Test
    fun tagsAreExact() {
        assertEquals(emptyList<Int>(), match("{Solo ~ 1BOY}"))
    }

    @TestFactory
    fun malformedGroupsExplain() = listOf(
        "{solo", "solo}", "{}", "{ }", "{solo ~}", "{~ solo}", "{solo ~ ~ 1boy}", "{solo 1boy}", "{{solo}}",
        "{a ~ {b}}", "solo{", "x{y}", "-{solo ~ 1boy}", "~", "~-", "{-}", "solo ~ 1boy",
    ).map { query ->
        DynamicTest.dynamicTest(query) {
            val out = matchSavedPosts(posts(), query, emptyList())
            assertTrue(out.indexes.isEmpty())
            assertEquals(malformedGroupExplanation(), out.explanation)
        }
    }

    @TestFactory
    fun unsupportedOperatorsWinOverGroups() = listOf(
        "{solo ~ or}", "{solo ~ user:bob}", "date:2024", "sort:score", "~pool:3", "(solo ~ 1boy)", "solo or 1boy",
    ).map { query ->
        DynamicTest.dynamicTest(query) {
            val out = matchSavedPosts(posts(), query, emptyList())
            assertTrue(out.indexes.isEmpty())
            assertEquals(unsupportedExplanation(), out.explanation)
        }
    }

    @Test
    fun wildcards() {
        assertEquals(listOf(0, 2, 3), match("*_hair"))
        assertEquals(listOf(0, 2), match("blue_*"))
        assertEquals(listOf(0, 2, 3), match("*girl*"))
        assertEquals(listOf(1, 4), match("-*hair"))
        assertEquals(listOf(1, 4), match("{1b* ~ land*}"))
        assertEquals(listOf(0, 2), match("b*e_h*r"))
        assertEquals(emptyList<Int>(), match("Blue_*"))
    }

    private fun numbered() = listOf(
        MatchCandidate(listOf("a"), "general", 10.0, 800.0, 600.0, 100.0, "0123456789abcdef0123456789abcdef"),
        MatchCandidate(listOf("a"), "explicit", 50.0, 1920.0, 1080.0, 200.0, "fedcba9876543210fedcba9876543210"),
        MatchCandidate(listOf("a"), "Sensitive", null, 1000.0, 1000.0, 300.0, ""),
    )

    private fun matchNumbered(query: String): List<Int> {
        val out = matchSavedPosts(numbered(), query, emptyList())
        assertEquals("", out.explanation, query)
        return out.indexes
    }

    @Test
    fun numericMetaTags() {
        assertEquals(listOf(0, 1), matchNumbered("score:>=10"))
        assertEquals(listOf(1), matchNumbered("score:>10"))
        assertEquals(listOf(0), matchNumbered("score:10"))
        assertEquals(listOf(0, 2), matchNumbered("-score:>20"))
        assertEquals(listOf(2), matchNumbered("width:>=1000 height:<=1000"))
        assertEquals(listOf(0), matchNumbered("id:<200"))
        assertEquals(listOf(2), matchNumbered("ID:=300"))
        assertEquals(listOf(1, 2), matchNumbered("{score:>40 ~ id:300}"))
    }

    @Test
    fun ratingAndMd5() {
        assertEquals(listOf(1), matchNumbered("rating:explicit"))
        assertEquals(listOf(2), matchNumbered("rating:s"))
        assertEquals(listOf(1, 2), matchNumbered("-rating:g"))
        assertEquals(listOf(0), matchNumbered("rating:safe"))
        assertEquals(listOf(0), matchNumbered("md5:0123456789ABCDEF0123456789ABCDEF"))
        assertEquals(listOf(1), matchNumbered("md5:fed*"))
        assertEquals(listOf(0, 2), matchNumbered("-md5:fed*"))
    }

    @TestFactory
    fun unreadableValuesExplain() = listOf("score:abc", "width:>", "rating:x", "md5:xyz", "{a ~ id:}").map { query ->
        DynamicTest.dynamicTest(query) {
            val out = matchSavedPosts(numbered(), query, emptyList())
            assertTrue(out.indexes.isEmpty())
            assertTrue(out.explanation.startsWith("Local search could not read"), query)
            assertTrue(out.explanation.contains(query.removePrefix("{a ~ ").removeSuffix("}")))
        }
    }

    @Test
    fun explanationHints() {
        assertTrue(malformedValueExplanation("rating:x").endsWith("Ratings are general, sensitive, questionable or explicit."))
        assertTrue(malformedValueExplanation("md5:zz").contains("md5:<prefix>*"))
        assertTrue(malformedValueExplanation("score:abc").endsWith("score:>=10, width:<1000 or id:12345."))
    }

    @Test
    fun md5FromFileName() {
        assertEquals(
            "abcdef0123456789abcdef0123456789",
            md5FromFileUrl("https://img4.gelbooru.com/images/ab/cd/ABCDEF0123456789abcdef0123456789.jpg"),
        )
        assertEquals("", md5FromFileUrl("https://example.com/images/preview.jpg"))
    }

    @Test
    fun parsedShape() {
        val q = parseLocalQuery("a {b ~ -c} ~d ~e -f")
        assertEquals("", q.explanation)
        assertEquals(4, q.groups.size)
        assertEquals(1, q.groups[0].size)
        assertEquals(2, q.groups[1].size)
        assertEquals("c", q.groups[1][1].name)
        assertTrue(q.groups[1][1].negated)
        assertTrue(q.groups[2][0].negated)
        assertEquals(2, q.groups[3].size)
        assertEquals(QueryTerm.Kind.Score, parseLocalQuery("score:>=3").groups[0][0].kind)
        assertEquals(">=", parseLocalQuery("score:>=3").groups[0][0].op)
        assertEquals(3.0, parseLocalQuery("score:>=3").groups[0][0].number)
    }

    @Test
    fun splitQueryUsesJsWhitespace() {
        assertEquals(listOf("a", "b", "c"), splitQuery(" a b　\tc\n"))
        assertEquals(emptyList<String>(), splitQuery("   "))
    }

    @Test
    fun ratingsOpenWhenNoneOrAll() {
        assertTrue(ratingsOpen(emptyList()))
        assertTrue(ratingsOpen(RATING_ORDER))
        assertFalse(ratingsOpen(listOf("general")))
    }

    @Test
    fun jsTextHelpers() {
        assertEquals("\"a\\\"b\\\\\\n\\u0001\\ud800\"", jsQuote("a\"b\\\n\u0001\ud800"))
        assertEquals("\"😀\"", jsQuote("😀"))
        assertEquals("0", jsNumber(0.0))
        assertEquals("0", jsNumber(-0.0))
        assertEquals("800", jsNumber(800.0))
        assertEquals("-1.5", jsNumber(-1.5))
        assertEquals("0.000001", jsNumber(0.000001))
        assertEquals("1e-7", jsNumber(1e-7))
        assertEquals("1e+21", jsNumber(1e21))
        assertEquals("100000000000000000000", jsNumber(1e20))
        assertEquals("1.7976931348623157e+308", jsNumber(Double.MAX_VALUE))
        assertEquals("0.1", jsNumber(0.1))
        assertEquals("1700000000000", jsNumber(1.7e12))
        assertEquals("123.456", jsNumber(123.456))
    }
}
