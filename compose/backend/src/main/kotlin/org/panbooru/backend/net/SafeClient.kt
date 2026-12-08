package org.panbooru.backend.net

import kotlinx.coroutines.suspendCancellableCoroutine
import okhttp3.Call
import okhttp3.Callback
import okhttp3.Dns
import okhttp3.HttpUrl
import okhttp3.HttpUrl.Companion.toHttpUrlOrNull
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response
import okio.Buffer
import okio.buffer
import okio.sink
import java.io.File
import java.io.IOException
import java.net.InetAddress
import java.net.UnknownHostException
import java.util.concurrent.TimeUnit
import kotlin.coroutines.resume

sealed interface FetchResult {
    class Ok(val bytes: ByteArray, val contentType: String?) : FetchResult {
        override fun toString() = "Ok(${bytes.size} bytes, $contentType)"
    }
    data class Rejected(val reason: String) : FetchResult
    data class Http(val status: Int) : FetchResult
    data object RateLimited : FetchResult
    data class Network(val message: String) : FetchResult
}

/** Thrown by the policy DNS so the rejection reason survives OkHttp's exception wrapping. */
private class PolicyRejection(val reason: String) : UnknownHostException(reason)

/**
 * The one HTTP client of the app (docs/NATIVE-PLAN.md section 6). Every request passes
 * [checkUrl] before any connection, every DNS answer passes [checkAddresses] (OkHttp connects
 * only to the addresses the DNS returned, so the checked answer is the one used), and redirects
 * are refused. 429 and 5xx are reported as [FetchResult.RateLimited]; nothing here retries.
 *
 * Bodies are capped ([get] reads at most `maxBytes` into memory; [download] streams to a file).
 * Like gelboorufetcher.cpp, a 429 or 5xx puts that [FetchKind] into backoff: further calls return
 * [FetchResult.RateLimited] without a request until `min(5 min, 2 s * 2^(n-1))` or the server's
 * Retry-After has passed. Requests already in flight count as one failure.
 *
 * [testOrigin] is for tests only: requests to that origin (a MockWebServer) are checked as if
 * they went to https://<first API host>, and its host skips the address check. [clock] too.
 */
class SafeClient internal constructor(
    private val options: DestinationOptions,
    dns: Dns,
    private val testOrigin: HttpUrl?,
    private val clock: () -> Long = System::currentTimeMillis,
) {
    constructor(options: DestinationOptions = DestinationOptions(), dns: Dns = Dns.SYSTEM) : this(options, dns, null)

    private class Backoff(var failures: Int = 0, var lastFailureMs: Long = 0, var nextAllowedMs: Long = 0)

    private val backoff = mapOf(FetchKind.Api to Backoff(), FetchKind.Media to Backoff())

    private fun limited(kind: FetchKind): Boolean = synchronized(backoff) { backoff.getValue(kind).nextAllowedMs > clock() }

    private fun recordFailure(kind: FetchKind, retryAfterMs: Long, sentAtMs: Long) = synchronized(backoff) {
        val s = backoff.getValue(kind)
        val now = clock()
        if (s.failures > 0 && sentAtMs <= s.lastFailureMs) {
            // Sent before the failure that started this wait: same episode, don't escalate.
            s.nextAllowedMs = maxOf(s.nextAllowedMs, now + retryAfterMs)
            return@synchronized
        }
        s.failures = minOf(s.failures + 1, 30)
        s.lastFailureMs = now
        var wait = BACKOFF_BASE_MS
        for (i in 1 until s.failures) {
            if (wait >= BACKOFF_CAP_MS) break
            wait *= 2
        }
        s.nextAllowedMs = now + maxOf(minOf(wait, BACKOFF_CAP_MS), retryAfterMs)
    }

    private fun recordSuccess(kind: FetchKind, sentAtMs: Long) = synchronized(backoff) {
        val s = backoff.getValue(kind)
        if (sentAtMs <= s.lastFailureMs) return@synchronized // an older request finishing late
        s.failures = 0
        s.nextAllowedMs = 0
    }

    private val testPrefix = testOrigin?.let { "${it.scheme}://${it.host}:${it.port}" }

    private val client = OkHttpClient.Builder()
        .followRedirects(false)
        .followSslRedirects(false)
        .connectTimeout(15, TimeUnit.SECONDS)
        .readTimeout(30, TimeUnit.SECONDS)
        .dns(object : Dns {
            override fun lookup(hostname: String): List<InetAddress> {
                val answers = dns.lookup(hostname)
                if (testOrigin != null && hostname == testOrigin.host) return answers
                val verdict = checkAddresses(answers)
                if (!verdict.ok) throw PolicyRejection(verdict.reason)
                return answers
            }
        })
        .build()

    private fun policyUrl(url: String): String =
        if (testPrefix != null && url.startsWith(testPrefix)) "https://${options.apiHosts.first()}" + url.removePrefix(testPrefix)
        else url

    /** Fetches into memory; bodies over [maxBytes] give `Rejected("size")`. */
    suspend fun get(url: String, kind: FetchKind, maxBytes: Long = MAX_FETCH_BYTES): FetchResult =
        execute(url, kind) { response ->
            val body = response.body!!
            if (body.contentLength() > maxBytes) return@execute FetchResult.Rejected("size")
            val buffer = Buffer()
            val source = body.source()
            while (source.read(buffer, 8192) != -1L) {
                if (buffer.size > maxBytes) return@execute FetchResult.Rejected("size")
            }
            FetchResult.Ok(buffer.readByteArray(), response.header("Content-Type"))
        }

    /**
     * Streams the body to [dest] (replacing it). On success the result is an empty
     * [FetchResult.Ok]; on any failure, including over [maxBytes], [dest] is deleted.
     */
    suspend fun download(url: String, kind: FetchKind, dest: File, maxBytes: Long = MAX_DOWNLOAD_BYTES): FetchResult {
        val r = execute(url, kind) { response ->
            val body = response.body!!
            if (body.contentLength() > maxBytes) return@execute FetchResult.Rejected("size")
            val source = body.source()
            dest.sink().buffer().use { sink ->
                var total = 0L
                val buffer = Buffer()
                while (true) {
                    val n = source.read(buffer, 65536)
                    if (n == -1L) break
                    total += n
                    if (total > maxBytes) return@execute FetchResult.Rejected("size")
                    sink.write(buffer, n)
                }
            }
            FetchResult.Ok(ByteArray(0), response.header("Content-Type"))
        }
        if (r !is FetchResult.Ok) dest.delete()
        return r
    }

    private suspend fun execute(url: String, kind: FetchKind, read: (Response) -> FetchResult): FetchResult {
        val verdict = checkUrl(policyUrl(url), kind, options)
        if (!verdict.ok) return FetchResult.Rejected(verdict.reason)
        val httpUrl = url.toHttpUrlOrNull() ?: return FetchResult.Rejected("invalid-url")
        if (limited(kind)) return FetchResult.RateLimited
        // As gelboorufetcher.cpp: a fixed UA and Accept; Gelbooru's image hosts redirect requests
        // without a gelbooru.com referrer, so media (only) sends a fixed Referer.
        val request = Request.Builder().url(httpUrl).get()
            .header("User-Agent", "Panbooru/0.1")
            .header("Accept", if (kind == FetchKind.Api) "application/json, */*;q=0.1" else "*/*")
            .apply { if (kind == FetchKind.Media) header("Referer", "https://gelbooru.com/") }
            .build()
        val call = client.newCall(request)
        val sentAt = clock()
        return suspendCancellableCoroutine { cont ->
            cont.invokeOnCancellation { call.cancel() }
            call.enqueue(object : Callback {
                override fun onFailure(call: Call, e: IOException) {
                    cont.resume(failure(e))
                }

                override fun onResponse(call: Call, response: Response) {
                    val result = try {
                        response.use { result(it, kind, sentAt, read) }
                    } catch (e: IOException) {
                        failure(e)
                    }
                    cont.resume(result)
                }
            })
        }
    }

    private fun result(response: Response, kind: FetchKind, sentAt: Long, read: (Response) -> FetchResult): FetchResult {
        val code = response.code
        if (!checkRedirect(code).ok) return FetchResult.Rejected("redirect")
        if (code == 429 || code >= 500) {
            recordFailure(kind, retryAfterMs(response.header("Retry-After")), sentAt)
            return FetchResult.RateLimited
        }
        if (!response.isSuccessful) return FetchResult.Http(code)
        recordSuccess(kind, sentAt)
        return read(response)
    }

    private fun failure(e: Throwable): FetchResult {
        var cause: Throwable? = e
        while (cause != null) {
            if (cause is PolicyRejection) return FetchResult.Rejected(cause.reason)
            cause = cause.cause ?: cause.suppressed.firstOrNull()
        }
        return FetchResult.Network(e.javaClass.simpleName) // no message: it may contain the URL
    }

    companion object {
        const val MAX_FETCH_BYTES = 32L * 1024 * 1024
        const val MAX_DOWNLOAD_BYTES = 4L shl 30
        private const val BACKOFF_BASE_MS = 2_000L
        private const val BACKOFF_CAP_MS = 5 * 60 * 1000L

        /** Retry-After in delay seconds, capped at an hour; 0 when absent or not a number (HTTP dates are not read). */
        internal fun retryAfterMs(value: String?): Long {
            val seconds = value?.trim()?.toLongOrNull() ?: return 0
            return seconds.coerceIn(0, 3600) * 1000
        }
    }
}
