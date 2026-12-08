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
 * [testOrigin] is for tests only: requests to that origin (a MockWebServer) are checked as if
 * they went to https://<first API host>, and its host skips the address check.
 */
class SafeClient internal constructor(
    private val options: DestinationOptions,
    dns: Dns,
    private val testOrigin: HttpUrl?,
) {
    constructor(options: DestinationOptions = DestinationOptions(), dns: Dns = Dns.SYSTEM) : this(options, dns, null)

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

    suspend fun get(url: String, kind: FetchKind): FetchResult {
        val verdict = checkUrl(policyUrl(url), kind, options)
        if (!verdict.ok) return FetchResult.Rejected(verdict.reason)
        val httpUrl = url.toHttpUrlOrNull() ?: return FetchResult.Rejected("invalid-url")
        // As gelboorufetcher.cpp: a fixed UA and Accept; Gelbooru's image hosts redirect requests
        // without a gelbooru.com referrer, so media (only) sends a fixed Referer.
        val request = Request.Builder().url(httpUrl).get()
            .header("User-Agent", "Panbooru/0.1")
            .header("Accept", if (kind == FetchKind.Api) "application/json, */*;q=0.1" else "*/*")
            .apply { if (kind == FetchKind.Media) header("Referer", "https://gelbooru.com/") }
            .build()
        val call = client.newCall(request)
        return suspendCancellableCoroutine { cont ->
            cont.invokeOnCancellation { call.cancel() }
            call.enqueue(object : Callback {
                override fun onFailure(call: Call, e: IOException) {
                    cont.resume(failure(e))
                }

                override fun onResponse(call: Call, response: Response) {
                    val result = try {
                        response.use(::result)
                    } catch (e: IOException) {
                        failure(e)
                    }
                    cont.resume(result)
                }
            })
        }
    }

    private fun result(response: Response): FetchResult {
        val code = response.code
        if (!checkRedirect(code).ok) return FetchResult.Rejected("redirect")
        if (code == 429 || code >= 500) return FetchResult.RateLimited
        if (!response.isSuccessful) return FetchResult.Http(code)
        return FetchResult.Ok(response.body!!.bytes(), response.header("Content-Type"))
    }

    private fun failure(e: Throwable): FetchResult {
        var cause: Throwable? = e
        while (cause != null) {
            if (cause is PolicyRejection) return FetchResult.Rejected(cause.reason)
            cause = cause.cause ?: cause.suppressed.firstOrNull()
        }
        return FetchResult.Network(e.javaClass.simpleName) // no message: it may contain the URL
    }
}
