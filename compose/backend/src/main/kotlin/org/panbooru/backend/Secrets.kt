package org.panbooru.backend

/** Credential storage. [get] returns "" when the key is not set and null when it could not be read. */
interface Secrets {
    fun get(key: String): String?
    fun set(key: String, value: String): Boolean
    fun remove(key: String)
}

/** Keys under which the Gelbooru settings live (src/backend/source/gelbooruclient.h). */
object SecretKeys {
    const val USER_ID = "gelbooru.userId"
    const val API_KEY = "gelbooru.apiKey"
    /** "1" or "0". */
    const val VALIDATED = "gelbooru.validated"
}
