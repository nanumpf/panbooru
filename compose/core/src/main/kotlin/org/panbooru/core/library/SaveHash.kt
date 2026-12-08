package org.panbooru.core.library

import java.net.IDN
import java.security.MessageDigest

// Port of canonicalFileUrl, metadataHash, snapshotJson and validMetadata from itemstore.cpp. The
// stored hash and snapshot text must be byte-identical with what the Qt app writes.

const val HASH_VERSION = 1

data class PostMetadata(
    val source: String = "gelbooru",
    val remoteId: String,
    val tags: List<String>,
    val width: Double,
    val height: Double,
    val fileUrl: String,
    val previewUrl: String = "",
    val rating: String = "",
    val score: Double? = null,
    val fileSize: Double? = null,
    /** Unix milliseconds. */
    val postedAt: Double? = null,
)

private fun jsTrim(s: String): String = s.trim { isQtSpace(it) || it == '﻿' }

/** WHATWG path percent-encode set: C0 controls, space, " # < > ? ^ ` { } and non-ASCII. */
private fun pathEncode(b: Int): Boolean =
    b <= 0x20 || b == 0x22 || b == 0x23 || b == 0x3c || b == 0x3e || b == 0x3f || b == 0x5e ||
        b == 0x60 || b == 0x7b || b == 0x7d || b >= 0x7f

private fun encodeSegment(segment: String): String {
    val out = StringBuilder()
    for (byte in segment.toByteArray(Charsets.UTF_8)) {
        val b = byte.toInt() and 0xff
        if (pathEncode(b)) out.append('%').append(b.toString(16).padStart(2, '0').uppercase()) else out.append(b.toChar())
    }
    return out.toString()
}

private fun dotSegment(s: String) = s.lowercase().let { it == "." || it == "%2e" }

private fun doubleDotSegment(s: String) = s.lowercase().let { it == ".." || it == ".%2e" || it == "%2e." || it == "%2e%2e" }

/** `QUrl::fromPercentEncoding`: valid `%XX` escapes become bytes, the result is read as UTF-8. */
private fun percentDecode(s: String): String {
    val bytes = s.toByteArray(Charsets.UTF_8)
    val out = java.io.ByteArrayOutputStream(bytes.size)
    var i = 0
    while (i < bytes.size) {
        val b = bytes[i].toInt()
        if (b == '%'.code && i + 2 < bytes.size && hexValue(bytes[i + 1]) >= 0 && hexValue(bytes[i + 2]) >= 0) {
            out.write(hexValue(bytes[i + 1]) * 16 + hexValue(bytes[i + 2]))
            i += 3
        } else {
            out.write(b)
            i++
        }
    }
    return String(out.toByteArray(), Charsets.UTF_8)
}

private fun hexValue(b: Byte): Int = when (b.toInt().toChar()) {
    in '0'..'9' -> b - '0'.code.toByte()
    in 'a'..'f' -> b - 'a'.code.toByte() + 10
    in 'A'..'F' -> b - 'A'.code.toByte() + 10
    else -> -1
}

private val SCHEME = Regex("^([A-Za-z][A-Za-z0-9+.-]*):")
private val PORT = Regex("[+-]?\\d+")

/**
 * What `new URL(x)` serialises to with query, fragment and userinfo cleared, for http(s) URLs;
 * empty for anything else.
 */
fun canonicalFileUrl(url: String): String {
    // Leading/trailing C0 controls and spaces go; tabs and newlines inside are dropped.
    val trimmed = url.trim { it.code <= 0x20 }.filter { it != '\t' && it != '\n' && it != '\r' }
    val sm = SCHEME.find(trimmed) ?: return ""
    val scheme = sm.groupValues[1].lowercase()
    if (scheme != "http" && scheme != "https") return ""
    var rest = trimmed.substring(sm.value.length).trimStart('/', '\\')

    var cut = rest.length
    for (i in rest.indices) {
        val c = rest[i]
        if (c == '/' || c == '\\' || c == '?' || c == '#') {
            cut = i
            break
        }
    }
    var authority = rest.substring(0, cut)
    val remainder = rest.substring(cut)
    val at = authority.lastIndexOf('@')
    if (at >= 0) authority = authority.substring(at + 1)

    var host = authority
    var portText = ""
    val colon = authority.lastIndexOf(':')
    if (colon >= 0 && !authority.substring(colon).contains(']')) {
        host = authority.substring(0, colon)
        portText = authority.substring(colon + 1)
    }
    host = percentDecode(host)
    if (host.isEmpty()) return ""
    host = if (host.all { it.code < 0x80 }) {
        host.lowercase()
    } else {
        try {
            IDN.toASCII(host, IDN.ALLOW_UNASSIGNED)
        } catch (_: IllegalArgumentException) {
            ""
        }
    }
    if (host.isEmpty()) return ""
    var port = ""
    if (portText.isNotEmpty()) {
        val value = (if (PORT.matches(portText)) portText.toIntOrNull() else null) ?: return ""
        if (value < 0 || value > 65535) return ""
        val default = if (scheme == "https") 443 else 80
        if (value != default) port = ":$value"
    }

    var pathEnd = remainder.length
    for (i in remainder.indices) {
        if (remainder[i] == '?' || remainder[i] == '#') {
            pathEnd = i
            break
        }
    }
    val path = remainder.substring(0, pathEnd).replace('\\', '/')
    val out = ArrayList<String>()
    if (path.isNotEmpty()) {
        val segments = path.substring(1).split('/') // keeps empty segments
        segments.forEachIndexed { i, seg ->
            val last = i == segments.size - 1
            if (doubleDotSegment(seg)) {
                if (out.isNotEmpty()) out.removeAt(out.size - 1)
                if (last) out.add("")
            } else if (dotSegment(seg)) {
                if (last) out.add("")
            } else {
                out.add(encodeSegment(seg))
            }
        }
    }
    return "$scheme://$host$port/${out.joinToString("/")}"
}

private fun sortedTags(tags: List<String>): List<String> = tags.sorted() // UTF-16 code unit order, stable

private fun jsonStringArray(values: List<String>): String = values.joinToString(",", "[", "]") { jsQuote(it) }

private fun optionalFields(m: PostMetadata, canonicalUrl: String): String {
    val out = StringBuilder()
    val preview = jsTrim(m.previewUrl)
    if (preview.isNotEmpty()) {
        val canonical = canonicalFileUrl(preview)
        if (canonical.isNotEmpty() && canonical != canonicalUrl) out.append(",\"previewUrl\":").append(jsQuote(canonical))
    }
    if (m.rating.isNotEmpty()) out.append(",\"rating\":").append(jsQuote(m.rating))
    m.score?.takeIf { it.isFinite() }?.let { out.append(",\"score\":").append(jsNumber(it)) }
    m.fileSize?.takeIf { it.isFinite() && it >= 0 }?.let { out.append(",\"fileSize\":").append(jsNumber(it)) }
    m.postedAt?.takeIf { it.isFinite() }?.let { out.append(",\"postedAt\":").append(jsNumber(it)) }
    return out.toString()
}

/** Lowercase SHA-256 hex of `[source,remoteId,sortedTags,width,height,canonicalFileUrl]` as JSON text. */
fun metadataHash(m: PostMetadata): String {
    val canonical = "[" + jsQuote(m.source) + "," + jsQuote(m.remoteId) + "," + jsonStringArray(sortedTags(m.tags)) + "," +
        jsNumber(m.width) + "," + jsNumber(m.height) + "," + jsQuote(canonicalFileUrl(m.fileUrl)) + "]"
    val digest = MessageDigest.getInstance("SHA-256").digest(canonical.toByteArray(Charsets.UTF_8))
    return digest.joinToString("") { (it.toInt() and 0xff).toString(16).padStart(2, '0') }
}

/** The snapshot JSON text stored in `post_snapshots.snapshot`: key order and number formatting as `JSON.stringify`. */
fun snapshotJson(m: PostMetadata): String {
    val canonical = canonicalFileUrl(m.fileUrl)
    return "{\"source\":" + jsQuote(m.source) + ",\"remoteId\":" + jsQuote(m.remoteId) +
        ",\"tags\":" + jsonStringArray(sortedTags(m.tags)) + ",\"width\":" + jsNumber(m.width) +
        ",\"height\":" + jsNumber(m.height) + ",\"fileUrl\":" + jsQuote(canonical) +
        optionalFields(m, canonical) + "}"
}

/** Whether a post carries enough to be saved: non-empty id, parseable http(s) file URL, finite size. */
fun validMetadata(m: PostMetadata): Boolean =
    m.remoteId.isNotEmpty() && m.source.isNotEmpty() && m.width.isFinite() && m.height.isFinite() &&
        canonicalFileUrl(m.fileUrl).isNotEmpty()
