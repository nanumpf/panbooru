package org.panbooru.backend

import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

/** Port of tests/tst_redact.cpp, plus the plan's query case. */
class LogTest {
    private val ref = "2WYjr8ACCZ-XXJU6lEp_xb-jjO0bZbLxq9RMM6foCJb_pzT9LTrf4eL_mdo6f8KlyUGfgSCL6J3zx-" +
        "f8RchzLOYwyzK2jZJMbmiqdkgSm_" +
        "oKt-u7w-6anfKU-CqRtnwxUZGdrAY0zrzd6pkAa5NBmoQZDBsE3UpYRpBX6OZQL5u_" +
        "E1V4IDi65wp5jliZpcWcVjwmmN4AaohEe1-tg8"
    private val session = "s3cr3tSessionValue_abcDEF-123"
    private val defaultSink = Log.sink

    @After fun restore() { Log.sink = defaultSink }

    @Test
    fun redactsQueryCredentials() {
        assertEquals(
            "index.php?s=post&api_key=<redacted>&user_id=<redacted>",
            Log.redact("index.php?s=post&api_key=abc&user_id=42"),
        )
    }

    @Test
    fun cookies() {
        listOf(
            "Cookie: panbooru_session=$session; other=1",
            "Set-Cookie: panbooru_session=$session; Path=/; HttpOnly; SameSite=Lax",
            "got panbooru_session=$session back",
            "{\"cookie\":\"panbooru_session=$session\"}",
            "COOKIE: PANBOORU_SESSION=$session",
        ).forEach { assertFalse(it, Log.redact(it).contains(session)) }
    }

    @Test
    fun credentials() {
        listOf(
            """{"password":"hunter2hunter2"}""" to "hunter2hunter2",
            "password=hunter2hunter2&x=1" to "hunter2hunter2",
            """{"newPassword": "pw-NEW-123456"}""" to "pw-NEW-123456",
            """{"currentPassword":"pw-OLD-123456"}""" to "pw-OLD-123456",
            "https://x/index.php?api_key=ABCDEF0123456789&user_id=424242" to "ABCDEF0123456789",
            "https://x/index.php?api_key=ABCDEF0123456789&user_id=424242" to "424242",
            """{"userId":"9876543"}""" to "9876543",
            """{"apiKey": "sekrit-api-key-value"}""" to "sekrit-api-key-value",
            """{"token":"bootstrap-token-9f8e7d6c"}""" to "bootstrap-token-9f8e7d6c",
            "bootstrapToken=bootstrap-token-9f8e7d6c" to "bootstrap-token-9f8e7d6c",
            "Authorization: Bearer abc.def.ghi-secret" to "abc.def.ghi-secret",
            "{\"mediaRef\":\"$ref\"}" to ref,
        ).forEach { (text, secret) -> assertFalse(Log.redact(text), Log.redact(text).contains(secret)) }
    }

    @Test
    fun mediaRefs() {
        listOf(
            "GET /api/media/$ref?recipe=thumb",
            "image://api/media/$ref?recipe=thumb",
            "failed to decode $ref",
            "http://127.0.0.1:5555/tok/api/media/$ref",
        ).forEach {
            val out = Log.redact(it)
            assertFalse(out, out.contains(ref.take(40)))
            assertFalse(out, out.contains(ref.takeLast(40)))
        }
    }

    @Test
    fun harmlessTextSurvives() {
        val text = "GET /api/library/items?limit=20 -> 200 OK in 12 ms"
        assertEquals(text, Log.redact(text))
        val uuid = "GET /api/library/originals/0f96fa9f-5f4c-4c1c-a6ee-45ce40fbf9c8"
        assertEquals(uuid, Log.redact(uuid))
    }

    @Test
    fun redactedWritesOnlyTheRedactedText() {
        val written = mutableListOf<String>()
        Log.sink = { _, message -> written += message }
        Log.redacted("panbooru", "Cookie: panbooru_session=$session password=hunter2hunter2 api_key=ABCDEF0123456789")
        val out = written.single()
        listOf(session, "hunter2hunter2", "ABCDEF0123456789").forEach { assertFalse(out, out.contains(it)) }
    }
}
