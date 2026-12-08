package org.panbooru.app

import okhttp3.Dns
import org.panbooru.backend.net.SafeClient
import org.robolectric.TestLifecycleApplication
import java.lang.reflect.Method
import java.net.InetAddress
import java.net.UnknownHostException
import java.util.Collections

/**
 * Host tests need no network (AGENTS.md). All network access goes through the Backend's
 * [SafeClient], and its policy rejects IP literals, so every request that would leave the machine
 * first asks this DNS for a host name. It answers none and records the attempt.
 */
class OfflineDns : Dns {
    val attempts: MutableList<String> = Collections.synchronizedList(mutableListOf())

    override fun lookup(hostname: String): List<InetAddress> {
        attempts.add(hostname)
        throw UnknownHostException("host tests are offline: $hostname")
    }
}

/**
 * The application of every Robolectric test (robolectric.properties): a [Backend] whose client
 * resolves nothing, and a check after each test that fails it if it tried to reach any host.
 * Fixtures that render media should use URLs the destination policy refuses (a `.invalid` host),
 * so nothing is even looked up.
 */
class OfflineTestApp : PanbooruApp(), TestLifecycleApplication {
    val dns = OfflineDns()

    override fun createBackend(): Backend = Backend(this, safe = SafeClient(dns = dns))

    override fun beforeTest(method: Method) {}

    override fun prepareTest(test: Any) {}

    /**
     * Fails a test that tried the network. Robolectric runs this after the test body and keeps
     * the body's own failure first, with this one suppressed under it, so a network attempt
     * never hides why a test failed (pinned by OfflineGuardTest).
     */
    override fun afterTest(method: Method) {
        val tried = synchronized(dns.attempts) { dns.attempts.toList() }
        if (tried.isNotEmpty()) throw AssertionError("${method.name} tried to reach the network: ${tried.distinct()}")
    }
}
