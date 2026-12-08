package org.panbooru.backend.net

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.InetAddress

/** Port of tests/tst_destinationpolicy.cpp (same URLs, addresses and reasons). */
class DestinationPolicyTest {
    private val opts = DestinationOptions()
    private val api = FetchKind.Api
    private val media = FetchKind.Media

    @Test
    fun accepted() {
        listOf(
            "https://gelbooru.com/index.php?page=dapi&s=post&q=index&json=1" to api,
            "https://gelbooru.com/images/abc.png" to media,
            "https://img3.gelbooru.com/images/0a/1b/x_y-z.jpg" to media,
            "https://img4.gelbooru.com/thumbnails/0a/1b/thumbnail_x.jpg" to media,
            "https://img12.gelbooru.com/samples/ff/00/sample_x.jpg" to media,
        ).forEach { (url, kind) ->
            val v = checkUrl(url, kind, opts)
            assertTrue("$url: ${v.reason}", v.ok)
        }
    }

    @Test
    fun rejected() {
        listOf(
            Triple("http://gelbooru.com/index.php", api, "scheme"),
            Triple("ftp://gelbooru.com/index.php", api, "scheme"),
            Triple("file:///etc/passwd", api, "invalid-url"),
            Triple("/index.php", api, "invalid-url"),
            Triple("https://user:pw@gelbooru.com/index.php", api, "userinfo"),
            Triple("https://user@gelbooru.com/index.php", api, "userinfo"),
            Triple("https://gelbooru.com@evil.test/index.php", api, "userinfo"),
            Triple("https://gelbooru.com/index.php#x", api, "fragment"),
            Triple("https://gelbooru.com:8443/index.php", api, "port"),
            Triple("https://gelbooru.com:443/index.php", api, "port"),
            Triple("https://93.184.216.34/index.php", api, "ip-literal"),
            Triple("https://127.0.0.1/index.php", api, "ip-literal"),
            Triple("https://[2606:2800:220:1::1]/index.php", api, "ip-literal"),
            Triple("https://[::1]/index.php", api, "ip-literal"),
            Triple("https://2130706433/index.php", api, "ip-literal"),
            Triple("https://0x7f000001/index.php", api, "ip-literal"),
            Triple("https://127.1/index.php", api, "ip-literal"),
            Triple("https://evil.test/index.php", api, "host"),
            Triple("https://gelbooru.com.evil.test/index.php", api, "host"),
            Triple("https://evilgelbooru.com/index.php", api, "host"),
            Triple("https://img3.gelbooru.com/index.php", api, "host"),
            Triple("https://gelbooru.com./index.php", api, "host"),
            Triple("https://gelbooru.com/other.php", api, "path"),
            Triple("https://gelbooru.com/x/../index.php", api, "path"),
            Triple("https://img3.gelbooru.com/images/0a/1b/x.jpg?a=1", media, "query"),
            Triple("https://img3.gelbooru.com/images/0a/1b/x.jpg?", media, "query"),
            Triple("https://cdn.evil.test/images/0a/1b/x.jpg", media, "host"),
            Triple("https://img3.evil.test/images/0a/1b/x.jpg", media, "host"),
            Triple("https://img3.gelbooru.com/images/../../etc/passwd", media, "path"),
            Triple("https://img3.gelbooru.com/images/0a/%2e%2e/x.jpg", media, "path"),
            Triple("https://img3.gelbooru.com/images/ZZ/1b/x.jpg", media, "path"),
            Triple("https://img3.gelbooru.com/private/0a/1b/x.jpg", media, "path"),
            Triple("https://gelbooru.com/index.php", media, "path"),
            Triple("https://img3.gelbooru.com/images/0a/1b/c/x.jpg", media, "path"),
            Triple("https://img3.gelbooru.com/images/0a/1b/x%2Fy.jpg", media, "path"),
        ).forEach { (url, kind, reason) ->
            val v = checkUrl(url, kind, opts)
            assertFalse("$url was accepted", v.ok)
            assertEquals(url, reason, v.reason)
        }
    }

    @Test
    fun addresses() {
        val blocked = listOf(
            "0.0.0.0", "0.1.2.3", "10.0.0.1", "10.255.255.255", "127.0.0.1", "127.8.8.8",
            "169.254.169.254", "172.16.0.1", "172.31.255.255", "192.168.1.1", "100.64.0.1",
            "100.127.255.255", "192.0.2.5", "198.51.100.5", "203.0.113.5", "224.0.0.1",
            "239.255.255.250", "255.255.255.255", "240.0.0.1", "198.18.0.1", "::", "::1",
            "fc00::1", "fd12:3456::1", "fe80::1", "fec0::1", "ff02::1", "2001:db8::1",
            "::ffff:127.0.0.1", "::ffff:10.1.2.3", "::ffff:192.168.0.9", "::127.0.0.1",
            "64:ff9b::7f00:1", "2002:7f00:1::1",
        )
        val allowed = listOf(
            "93.184.216.34", "8.8.8.8", "172.32.0.1", "100.128.0.1", "11.0.0.1", "169.253.0.1",
            "2606:2800:220:1:248:1893:25c8:1946", "2a00:1450:4001:81b::200e", "::ffff:8.8.8.8",
        )
        blocked.forEach { assertTrue(it, isBlockedAddress(InetAddress.getByName(it))) }
        allowed.forEach { assertFalse(it, isBlockedAddress(InetAddress.getByName(it))) }
    }

    @Test
    fun dnsAnswers() {
        assertEquals("dns", checkAddresses(emptyList()).reason)
        assertTrue(checkAddresses(listOf(InetAddress.getByName("93.184.216.34"))).ok)
        assertEquals("address", checkAddresses(listOf(InetAddress.getByName("93.184.216.34"), InetAddress.getByName("10.0.0.5"))).reason)
        assertEquals("address", checkAddresses(listOf(InetAddress.getByName("::1"))).reason)
    }

    @Test
    fun redirects() {
        assertTrue(checkRedirect(200).ok)
        assertTrue(checkRedirect(404).ok)
        listOf(301, 302, 303, 307, 308).forEach { assertEquals("redirect", checkRedirect(it).reason) }
    }
}
