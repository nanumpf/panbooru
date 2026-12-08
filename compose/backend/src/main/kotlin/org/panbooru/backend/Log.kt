package org.panbooru.backend

/**
 * The one logger (port of src/backend/log.cpp). Everything goes through [redacted], which strips
 * passwords, API keys, user ids, tokens, cookies and long opaque tokens before writing.
 */
object Log {
    private val ci = setOf(RegexOption.IGNORE_CASE)
    private val rules = listOf(
        // `Authorization: Bearer ...` style values.
        Regex("""(bearer\s+)[A-Za-z0-9._~+/=\-]+""", ci) to "$1<redacted>",
        // Cookie headers and name=value pairs for the session cookie.
        Regex("""(panbooru_session=)[^;\s,"']+""", ci) to "$1<redacted>",
        Regex("""((?:set-)?cookie\s*[:=]\s*)[^\r\n]+""", ci) to "$1<redacted>",
        // Query parameters and JSON fields that carry credentials.
        Regex(
            """((?:api_key|apiKey|user_id|userId|password|newPassword|currentPassword|token|""" +
                """bootstrapToken|secret|authorization|mediaRef|pass_hash)["']?\s*[:=]\s*["']?)[^&"'\s,}]+""",
            ci,
        ) to "$1<redacted>",
        // Opaque media references in API paths.
        Regex("""(/api/media/)[A-Za-z0-9_\-]{16,}""") to "$1<ref>",
        // Any other long opaque token.
        Regex("""(?<![A-Za-z0-9_\-])[A-Za-z0-9_\-]{100,}(?![A-Za-z0-9_\-])""") to "<token>",
    )

    /** Where redacted lines go; tests replace it. */
    @Volatile
    var sink: (tag: String, message: String) -> Unit = { tag, message -> android.util.Log.w(tag, message) }

    fun redact(text: String): String = rules.fold(text) { out, (pattern, replacement) -> pattern.replace(out, replacement) }

    fun redacted(tag: String, message: String) = sink(tag, redact(message))
}
