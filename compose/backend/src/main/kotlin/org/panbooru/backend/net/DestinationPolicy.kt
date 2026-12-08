package org.panbooru.backend.net

import java.net.Inet4Address
import java.net.InetAddress

/**
 * Outbound destination rules (docs/NATIVE-PLAN.md section 6), a port of
 * src/backend/net/destinationpolicy.cpp. Pure functions: no network, no DNS.
 *
 * URLs are checked as raw strings, not as OkHttp `HttpUrl`s: HttpUrl resolves `..`, hides an
 * explicit default port and cannot hold other schemes, which would let those cases through.
 */
enum class FetchKind { Api, Media }

data class DestinationOptions(
    /** Hosts that may be called with [FetchKind.Api]. */
    val apiHosts: List<String> = listOf("gelbooru.com"),
    /** Exact hosts that may serve media. */
    val mediaHosts: List<String> = listOf("gelbooru.com"),
    /** Media hosts of the form `img<N>.<suffix>` (Gelbooru's CDN shards). */
    val mediaShardSuffixes: List<String> = listOf("gelbooru.com"),
    /** The only path an API call may use. */
    val apiPath: String = "/index.php",
)

/**
 * Machine-readable reason when rejected: invalid-url, scheme, userinfo, fragment, port, query,
 * ip-literal, host, path, dns, address, redirect.
 */
data class Verdict(val ok: Boolean, val reason: String = "") {
    companion object {
        val accept = Verdict(true)
        fun reject(reason: String) = Verdict(false, reason)
    }
}

private val schemePattern = Regex("^([A-Za-z][A-Za-z0-9+.-]*):(.*)$", RegexOption.DOT_MATCHES_ALL)
private val ipLabel = Regex("^(?:0[xX][0-9a-fA-F]*|[0-9]+)$")
private val shard = Regex("^img[0-9]+\\.(.+)$")
private val mediaPath = Regex(
    "^/images/[A-Za-z0-9._-]+$|^/(?:images|thumbnails|samples)/[0-9a-f]{2}/[0-9a-f]{2}/[A-Za-z0-9._-]+$",
)

private fun looksLikeIpLiteral(host: String): Boolean {
    if (host.contains(':') || host.startsWith('[')) return true
    // Dotted quads and the integer/hex/octal spellings ("2130706433", "0x7f.1", "127.1").
    val parts = host.split('.')
    return parts.isNotEmpty() && parts.all { ipLabel.matches(it) }
}

private fun mediaHostAllowed(host: String, o: DestinationOptions): Boolean {
    if (host in o.mediaHosts) return true
    val m = shard.matchEntire(host) ?: return false
    return m.groupValues[1] in o.mediaShardSuffixes
}

private fun percentDecode(s: String): String {
    val out = java.io.ByteArrayOutputStream()
    var i = 0
    while (i < s.length) {
        val c = s[i]
        if (c == '%' && i + 2 < s.length) {
            val hex = s.substring(i + 1, i + 3).toIntOrNull(16)
            if (hex != null) { out.write(hex); i += 3; continue }
        }
        out.write(c.toString().toByteArray(Charsets.UTF_8))
        i++
    }
    return out.toString(Charsets.UTF_8.name())
}

private fun mediaPathOk(path: String) = mediaPath.matches(path) && !path.contains("..")

/**
 * Syntactic checks on the URL itself: HTTPS only; no userinfo, fragment, explicit port or IP
 * literal; host on the allow-list for [kind]; for media a media path pattern, no `..` and no
 * query; for API calls the fixed API path.
 */
fun checkUrl(url: String, kind: FetchKind, options: DestinationOptions): Verdict {
    val m = schemePattern.matchEntire(url) ?: return Verdict.reject("invalid-url")
    val scheme = m.groupValues[1].lowercase()
    val rest = m.groupValues[2]
    if (!rest.startsWith("//")) return Verdict.reject("invalid-url")
    val afterSlashes = rest.substring(2)
    val authorityEnd = afterSlashes.indexOfAny(charArrayOf('/', '?', '#')).let { if (it < 0) afterSlashes.length else it }
    val authority = afterSlashes.substring(0, authorityEnd)
    val tail = afterSlashes.substring(authorityEnd)
    if (authority.isEmpty()) return Verdict.reject("invalid-url")
    if (scheme != "https") return Verdict.reject("scheme")
    if (authority.contains('@')) return Verdict.reject("userinfo")
    if (tail.contains('#')) return Verdict.reject("fragment")

    val host: String
    if (authority.startsWith('[')) {
        val close = authority.indexOf(']')
        if (close < 0) return Verdict.reject("invalid-url")
        if (close + 1 < authority.length) return Verdict.reject("port")
        host = authority
    } else {
        if (authority.contains(':')) return Verdict.reject("port")
        host = authority.lowercase()
    }
    if (looksLikeIpLiteral(host)) return Verdict.reject("ip-literal")

    val queryAt = tail.indexOf('?')
    val path = if (queryAt < 0) tail else tail.substring(0, queryAt)
    if (kind == FetchKind.Media) {
        if (queryAt >= 0) return Verdict.reject("query")
        if (!mediaHostAllowed(host, options)) return Verdict.reject("host")
        // Check both the encoded and the decoded path so %2e%2e cannot slip through.
        if (!mediaPathOk(path) || !mediaPathOk(percentDecode(path))) return Verdict.reject("path")
    } else {
        if (host !in options.apiHosts) return Verdict.reject("host")
        if (path != options.apiPath) return Verdict.reject("path")
    }
    return Verdict.accept
}

private fun inV4(a: Long, net: Long, bits: Int): Boolean {
    val mask = if (bits == 0) 0L else (0xFFFFFFFFL shl (32 - bits)) and 0xFFFFFFFFL
    return (a and mask) == (net and mask)
}

private val blockedNets = listOf(
    0x00000000L to 8,  // "this" network
    0x0A000000L to 8,  // 10/8
    0x64400000L to 10, // 100.64/10 CGNAT
    0x7F000000L to 8,  // loopback
    0xA9FE0000L to 16, // link-local
    0xAC100000L to 12, // 172.16/12
    0xC0000000L to 24, // 192.0.0/24 IETF protocol assignments
    0xC0000200L to 24, // 192.0.2/24 documentation
    0xC0A80000L to 16, // 192.168/16
    0xC6120000L to 15, // 198.18/15 benchmarking
    0xC6336400L to 24, // 198.51.100/24 documentation
    0xCB007100L to 24, // 203.0.113/24 documentation
    0xE0000000L to 4,  // multicast
    0xF0000000L to 4,  // reserved + broadcast
)

private fun blockedV4(a: Long) = blockedNets.any { (net, bits) -> inV4(a, net, bits) }

private fun v4At(b: ByteArray, offset: Int): Long =
    ((b[offset].toLong() and 0xFF) shl 24) or ((b[offset + 1].toLong() and 0xFF) shl 16) or
        ((b[offset + 2].toLong() and 0xFF) shl 8) or (b[offset + 3].toLong() and 0xFF)

/**
 * True for loopback, private, link-local, CGNAT, documentation, multicast, reserved and
 * unspecified addresses (IPv4 and IPv6, including IPv4-mapped and NAT64 forms).
 */
fun isBlockedAddress(address: InetAddress): Boolean {
    val b = address.address
    if (address is Inet4Address || b.size == 4) return blockedV4(v4At(b, 0))
    if (b.size != 16) return true
    fun u(i: Int) = b[i].toInt() and 0xFF
    if ((0 until 10).all { u(it) == 0 }) {
        if (u(10) == 0xFF && u(11) == 0xFF) return blockedV4(v4At(b, 12)) // ::ffff:a.b.c.d
        if (u(10) == 0 && u(11) == 0) { // ::a.b.c.d, :: and ::1
            val v4 = v4At(b, 12)
            return v4 <= 1 || blockedV4(v4)
        }
    }
    val nat64 = u(0) == 0x00 && u(1) == 0x64 && u(2) == 0xFF && u(3) == 0x9B
    if (nat64 && (4 until 12).all { u(it) == 0 }) return blockedV4(v4At(b, 12)) // 64:ff9b::/96
    if (nat64 && u(4) == 0x00 && u(5) == 0x01) return true // 64:ff9b:1::/48
    if ((u(0) and 0xFE) == 0xFC) return true // fc00::/7 unique local
    if (u(0) == 0xFE && (u(1) and 0x80) == 0x80) return true // fe80::/10 and fec0::/10
    if (u(0) == 0xFF) return true // multicast
    if (u(0) == 0x20 && u(1) == 0x01 && u(2) == 0x0D && u(3) == 0xB8) return true // 2001:db8::/32
    if (u(0) == 0x20 && u(1) == 0x02) return blockedV4(v4At(b, 2)) // 6to4
    return false
}

/** Verdict for a DNS answer: empty answers and any blocked address reject (`dns` / `address`). */
fun checkAddresses(answers: List<InetAddress>): Verdict = when {
    answers.isEmpty() -> Verdict.reject("dns")
    answers.any(::isBlockedAddress) -> Verdict.reject("address")
    else -> Verdict.accept
}

/** Any 3xx status is refused. */
fun checkRedirect(status: Int): Verdict = if (status in 300..399) Verdict.reject("redirect") else Verdict.accept
