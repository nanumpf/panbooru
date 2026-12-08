package org.panbooru.backend.media

import java.io.File

/**
 * Rendered derivatives on disk: `<dir>/<recipe>/<id>.<ext>`, evicted least recently used first
 * (by modification time, which [get] refreshes) once the total passes [maxBytes].
 */
class DerivativeCache(private val dir: File, private val maxBytes: Long = 512L * 1024 * 1024) {
    private var total = -1L

    private fun safe(name: String) = name.isNotEmpty() && name.length <= 128 && name.all { it.isLetterOrDigit() || it == '_' || it == '-' }

    @Synchronized
    fun get(recipe: String, id: String): File? {
        if (!safe(recipe) || !safe(id)) return null
        val file = File(dir, recipe).listFiles { f -> f.name.substringBeforeLast('.') == id }?.firstOrNull() ?: return null
        file.setLastModified(System.currentTimeMillis())
        return file
    }

    @Synchronized
    fun put(recipe: String, id: String, extension: String, bytes: ByteArray): File? {
        if (!safe(recipe) || !safe(id) || !safe(extension)) return null
        val folder = File(dir, recipe).apply { mkdirs() }
        val file = File(folder, "$id.$extension")
        val tmp = File(folder, ".$id.$extension.tmp")
        if (total < 0) total = files().sumOf { it.length() }
        folder.listFiles { f -> f.name.substringBeforeLast('.') == id }?.forEach { total -= it.length(); it.delete() }
        tmp.writeBytes(bytes)
        if (!tmp.renameTo(file)) {
            tmp.delete()
            return null
        }
        total += bytes.size
        trim(keep = file)
        return file
    }

    private fun files(): List<File> =
        dir.listFiles()?.filter { it.isDirectory }?.flatMap { d -> d.listFiles()?.filter { it.isFile && !it.name.startsWith(".") }.orEmpty() }.orEmpty()

    private fun trim(keep: File) {
        if (total <= maxBytes) return
        for (f in files().sortedBy { it.lastModified() }) {
            if (total <= maxBytes) break
            if (f == keep) continue
            val size = f.length()
            if (f.delete()) total -= size
        }
    }
}
