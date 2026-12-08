package org.panbooru.core.library

import java.math.BigDecimal
import java.math.MathContext
import java.math.RoundingMode

// Pure query logic of the local library search. Port of src/backend/library/query.cpp.

/** General, Sensitive, Questionable, Explicit (lowercase), in the order the UI lists them. */
val RATING_ORDER: List<String> = listOf("general", "sensitive", "questionable", "explicit")

private fun chosenRatings(selected: List<String>): List<String> = RATING_ORDER.filter { it in selected }

/** True when the selection does not restrict ratings (none or all four chosen). */
fun ratingsOpen(selected: List<String>): Boolean {
    val n = chosenRatings(selected).size
    return n == 0 || n == RATING_ORDER.size
}

/** The Gelbooru rating terms for the selected ratings: none for none or all, else `rating:x` or exclusions. */
fun compileRatingTags(selected: List<String>): String {
    val chosen = chosenRatings(selected)
    if (chosen.isEmpty() || chosen.size == RATING_ORDER.size) return ""
    if (chosen.size == 1) return "rating:" + chosen.first()
    return RATING_ORDER.asReversed().filter { it !in chosen }.joinToString(" ") { "-rating:$it" }
}

/** `query.trim().split(/\s+/).filter(Boolean)` with JavaScript's whitespace set. */
fun splitQuery(q: String): List<String> {
    val tokens = ArrayList<String>()
    val current = StringBuilder()
    for (c in q) {
        if (isJsSpace(c)) {
            if (current.isNotEmpty()) {
                tokens.add(current.toString())
                current.setLength(0)
            }
        } else {
            current.append(c)
        }
    }
    if (current.isNotEmpty()) tokens.add(current.toString())
    return tokens
}

fun unsupportedExplanation(): String =
    "Local search does not support parentheses, or, date:, sort:, user:, fav: or pool:. " +
        "For either of two tags, write {a ~ b}. Posted dates only filter exploration."

fun malformedGroupExplanation(): String =
    "Local search could not read this OR group. Write it as {a ~ b ~ c}: " +
        "terms separated by ~, one level of braces."

fun malformedValueExplanation(term: String): String {
    val hint = when (term.substringBefore(':').lowercase()) {
        "rating" -> "Ratings are general, sensitive, questionable or explicit."
        "md5" -> "Write an MD5 as md5:<hex digits>, or md5:<prefix>* for its start."
        else -> "Compare numbers like score:>=10, width:<1000 or id:12345."
    }
    return "Local search could not read $term. $hint"
}

private val META_KEYS = listOf(
    "rating", "score", "id", "date", "sort", "order", "width", "height", "md5", "user", "fav", "pool",
    "parent", "source", "filetype", "ratio", "favcount", "updated", "status", "title",
)
private val LOCAL_META_KEYS = listOf("rating", "score", "width", "height", "id", "md5")

private fun isMetaKey(key: String) = META_KEYS.any { it.equals(key, ignoreCase = true) }
private fun isLocalMetaKey(key: String) = LOCAL_META_KEYS.any { it.equals(key, ignoreCase = true) }

private fun unsupportedQuery(query: String): Boolean {
    if (query.any { it == '(' || it == ')' }) return true
    for (token in splitQuery(query)) {
        val name = token.trimStart('{', '~', '-').trimEnd('}')
        if (name.equals("or", ignoreCase = true)) return true
        val colon = name.indexOf(':')
        if (colon > 0 && isMetaKey(name.substring(0, colon)) && !isLocalMetaKey(name.substring(0, colon))) return true
    }
    return false
}

/** One term. The post must match it, or must not when [negated] (`-term`). */
data class QueryTerm(
    val name: String,
    val negated: Boolean = false,
    val kind: Kind = Kind.Tag,
    val op: String = "",
    val number: Double = 0.0,
    val text: String = "",
) {
    enum class Kind { Tag, Pattern, Rating, Score, Width, Height, Id, Md5 }
}

/** Every group must match; a group matches when any of its terms does. When [explanation] is set, nothing matches. */
data class LocalQuery(val groups: List<List<QueryTerm>>, val explanation: String)

private fun ratingValue(value: String): String = when (value.lowercase()) {
    "general", "g", "safe" -> "general"
    "sensitive", "s" -> "sensitive"
    "questionable", "q" -> "questionable"
    "explicit", "e" -> "explicit"
    else -> ""
}

private val NUMBER = Regex("[+-]?(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?")
private val OPS = listOf(">=", "<=", ">", "<", "=")

/** Parses one term without its group marks; [bad] gets the term when its meta-tag value cannot be read. */
private fun termOf(text: String, bad: (String) -> Unit): QueryTerm {
    val negated = text.startsWith("-")
    val name = if (negated) text.substring(1) else text
    val colon = name.indexOf(':')
    val key = if (colon > 0) name.substring(0, colon).lowercase() else ""
    if (colon <= 0 || !isLocalMetaKey(key)) {
        return QueryTerm(name, negated, if (name.contains('*')) QueryTerm.Kind.Pattern else QueryTerm.Kind.Tag)
    }
    val value = name.substring(colon + 1)
    if (key == "rating") {
        val rating = ratingValue(value)
        if (rating.isEmpty()) bad(name)
        return QueryTerm(name, negated, QueryTerm.Kind.Rating, text = rating)
    }
    if (key == "md5") {
        val hex = value.lowercase()
        if (hex.isEmpty() || !hex.all { it.isDigit() || it in 'a'..'f' || it == '*' }) bad(name)
        return QueryTerm(name, negated, QueryTerm.Kind.Md5, text = hex)
    }
    val kind = when (key) {
        "score" -> QueryTerm.Kind.Score
        "width" -> QueryTerm.Kind.Width
        "height" -> QueryTerm.Kind.Height
        else -> QueryTerm.Kind.Id
    }
    var rest = value
    var op = "="
    for (candidate in OPS) {
        if (rest.startsWith(candidate)) {
            op = candidate
            rest = rest.substring(candidate.length)
            break
        }
    }
    val number = if (NUMBER.matches(rest)) rest.toDouble() else Double.NaN
    if (!number.isFinite()) bad(name)
    return QueryTerm(name, negated, kind, op, if (number.isFinite()) number else 0.0)
}

/** Native syntax: `*` wildcards, rating/score/width/height/id/md5 meta-tags, `{a ~ b}` and loose `~a ~b` OR groups. */
fun parseLocalQuery(q: String): LocalQuery {
    if (unsupportedQuery(q)) return LocalQuery(emptyList(), unsupportedExplanation())
    fun malformed() = LocalQuery(emptyList(), malformedGroupExplanation())
    val groups = ArrayList<List<QueryTerm>>()
    var bad = ""
    val markBad = { name: String -> if (bad.isEmpty()) bad = name }
    val loose = ArrayList<QueryTerm>()
    var group = ArrayList<QueryTerm>()
    var inGroup = false
    var expectTerm = false // inside a group: at its start or right after a `~`
    for (token in splitQuery(q)) {
        var from = 0
        var to = token.length
        var opens = 0
        var closes = 0
        while (from < to && token[from] == '{') { opens++; from++ }
        while (to > from && token[to - 1] == '}') { closes++; to-- }
        var inner = token.substring(from, to)
        if (opens > 1 || closes > 1 || inner.contains('{') || inner.contains('}')) return malformed()
        if (opens > 0) {
            if (inGroup) return malformed()
            inGroup = true
            expectTerm = true
            group = ArrayList()
        }
        if (inner.isNotEmpty()) {
            if (inGroup) {
                if (inner.startsWith("~")) {
                    if (expectTerm) return malformed()
                    expectTerm = true
                    inner = inner.substring(1)
                }
                if (inner.isNotEmpty()) {
                    val term = termOf(inner, markBad)
                    if (!expectTerm || term.name.isEmpty()) return malformed()
                    group.add(term)
                    expectTerm = false
                }
            } else if (inner.startsWith("~")) {
                val term = termOf(inner.substring(1), markBad)
                if (term.name.isEmpty()) return malformed()
                loose.add(term)
            } else {
                val term = termOf(inner, markBad)
                if (term.name.isNotEmpty()) groups.add(listOf(term)) // a lone "-" is ignored, as in the legacy matcher
            }
        }
        if (closes > 0) {
            if (!inGroup || expectTerm) return malformed()
            groups.add(group)
            inGroup = false
        }
    }
    if (inGroup) return malformed()
    if (bad.isNotEmpty()) return LocalQuery(emptyList(), malformedValueExplanation(bad))
    if (loose.isNotEmpty()) groups.add(loose)
    return LocalQuery(groups, "")
}

/**
 * What the matcher needs to know of one post. [rating] is empty when the post has none; a number
 * that is unknown never matches a comparison (so `-score:>5` keeps posts without a score).
 */
data class MatchCandidate(
    val tags: List<String>,
    val rating: String,
    val score: Double? = null,
    val width: Double? = null,
    val height: Double? = null,
    val id: Double? = null,
    val md5: String = "",
)

data class MatchOutcome(val indexes: List<Int>, val explanation: String)

/** The MD5 Gelbooru names its files with: the file name without extension, lowercase; empty if not 32 hex digits. */
fun md5FromFileUrl(url: String): String {
    var path = url
    val cut = path.indexOf('?')
    if (cut >= 0) path = path.substring(0, cut)
    var file = path.substring(path.lastIndexOf('/') + 1)
    val dot = file.indexOf('.')
    if (dot >= 0) file = file.substring(0, dot)
    if (file.length != 32) return ""
    if (!file.all { it.isDigit() || it.lowercaseChar() in 'a'..'f' }) return ""
    return file.lowercase()
}

/** `*` matches any run of characters; nothing else is special. Case-sensitive, like exact tags. */
private fun globMatch(pattern: String, text: String): Boolean {
    val star = pattern.indexOf('*')
    if (star < 0) return pattern == text
    if (!text.startsWith(pattern.substring(0, star))) return false
    var rest = pattern.substring(star + 1)
    var subject = text.substring(star)
    while (true) {
        val next = rest.indexOf('*')
        if (next < 0) return subject.length >= rest.length && subject.endsWith(rest)
        val piece = rest.substring(0, next)
        val at = subject.indexOf(piece)
        if (at < 0) return false
        subject = subject.substring(at + piece.length)
        rest = rest.substring(next + 1)
    }
}

private fun compare(value: Double?, op: String, number: Double): Boolean {
    if (value == null) return false
    return when (op) {
        ">=" -> value >= number
        "<=" -> value <= number
        ">" -> value > number
        "<" -> value < number
        else -> value == number
    }
}

private fun termMatches(term: QueryTerm, post: MatchCandidate): Boolean = when (term.kind) {
    QueryTerm.Kind.Tag -> term.name in post.tags
    QueryTerm.Kind.Pattern -> post.tags.any { globMatch(term.name, it) }
    QueryTerm.Kind.Rating -> post.rating.equals(term.text, ignoreCase = true)
    QueryTerm.Kind.Score -> compare(post.score, term.op, term.number)
    QueryTerm.Kind.Width -> compare(post.width, term.op, term.number)
    QueryTerm.Kind.Height -> compare(post.height, term.op, term.number)
    QueryTerm.Kind.Id -> compare(post.id, term.op, term.number)
    QueryTerm.Kind.Md5 -> post.md5.isNotEmpty() && globMatch(term.text, post.md5)
}

/**
 * Every group must have a matching term (or a negated term that does not match), and a restricting
 * rating selection must contain the post's rating.
 */
fun matchSavedPosts(posts: List<MatchCandidate>, query: String, ratings: List<String>): MatchOutcome {
    val parsed = parseLocalQuery(query)
    if (parsed.explanation.isNotEmpty()) return MatchOutcome(emptyList(), parsed.explanation)
    val open = ratingsOpen(ratings)
    val chosen = chosenRatings(ratings).toSet()
    val indexes = ArrayList<Int>()
    posts.forEachIndexed { i, post ->
        if (!open && post.rating !in chosen) return@forEachIndexed
        val all = parsed.groups.all { group -> group.any { termMatches(it, post) != it.negated } }
        if (all) indexes.add(i)
    }
    return MatchOutcome(indexes, "")
}

/** `JSON.stringify(string)`. */
fun jsQuote(s: String): String {
    val out = StringBuilder(s.length + 2).append('"')
    var i = 0
    while (i < s.length) {
        val c = s[i]
        when {
            c == '"' -> out.append("\\\"")
            c == '\\' -> out.append("\\\\")
            c == '\b' -> out.append("\\b")
            c == '\u000c' -> out.append("\\f")
            c == '\n' -> out.append("\\n")
            c == '\r' -> out.append("\\r")
            c == '\t' -> out.append("\\t")
            c.isHighSurrogate() && i + 1 < s.length && s[i + 1].isLowSurrogate() -> {
                out.append(c).append(s[i + 1])
                i++
            }
            c.code < 0x20 || c.isSurrogate() -> out.append("\\u").append(c.code.toString(16).padStart(4, '0'))
            else -> out.append(c)
        }
        i++
    }
    return out.append('"').toString()
}

/** `String(number)` for finite values: shortest round-trip digits, exponent form from 1e21 and below 1e-6. */
fun jsNumber(d: Double): String {
    if (d == 0.0) return "0"
    val abs = Math.abs(d)
    // Shortest digit count that round-trips; independent of the platform's Double.toString.
    var rounded = BigDecimal(abs)
    for (precision in 1..17) {
        val candidate = BigDecimal(abs).round(MathContext(precision, RoundingMode.HALF_EVEN))
        if (candidate.toDouble() == abs) {
            rounded = candidate
            break
        }
    }
    rounded = rounded.stripTrailingZeros()
    val digits = rounded.unscaledValue().toString()
    val k = digits.length
    val n = k - rounded.scale() // value = 0.digits * 10^n
    val out = when {
        n in k..21 -> digits + "0".repeat(n - k)
        n in 1..21 -> digits.substring(0, n) + "." + digits.substring(n)
        n in -5..0 -> "0." + "0".repeat(-n) + digits
        else -> {
            val e = n - 1
            val mantissa = if (k > 1) digits[0] + "." + digits.substring(1) else digits
            mantissa + "e" + (if (e < 0) "-" else "+") + Math.abs(e)
        }
    }
    return if (d < 0) "-$out" else out
}
