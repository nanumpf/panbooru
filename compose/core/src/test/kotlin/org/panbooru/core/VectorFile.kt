package org.panbooru.core

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonObject
import java.io.File

/** A vector file from the Qt app's tests/vectors (generated from the TypeScript originals). */
fun vectorFile(name: String): JsonObject {
    val dir = System.getProperty("vectorsDir") ?: error("vectorsDir system property not set")
    return Json.parseToJsonElement(File(dir, "$name.json").readText()).jsonObject
}
