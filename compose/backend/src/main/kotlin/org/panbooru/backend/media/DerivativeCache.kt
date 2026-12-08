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

    fun put(recipe: String, id: String, extension: String, bytes: ByteArray): File? {
        val staged = staging() ?: return null
        staged.writeBytes(bytes)
        return adopt(recipe, id, extension, staged)
    }

    /** A fresh file to write a download into before [adopt]ing it; [adopt] or delete it after. */
    fun staging(): File? {
        val folder = File(dir, ".staging").apply { mkdirs() }
        return runCatching { File.createTempFile("download", ".tmp", folder) }.getOrNull()
    }

    /** Moves [staged] (from [staging]) into the cache as `<recipe>/<id>.<extension>`; deletes it on failure. */
    @Synchronized
    fun adopt(recipe: String, id: String, extension: String, staged: File): File? {
        if (!safe(recipe) || !safe(id) || !safe(extension)) {
            staged.delete()
            return null
        }
        val folder = File(dir, recipe).apply { mkdirs() }
        val file = File(folder, "$id.$extension")
        if (total < 0) total = files().sumOf { it.length() }
        val size = staged.length()
        folder.listFiles { f -> f.name.substringBeforeLast('.') == id }?.forEach { total -= it.length(); it.delete() }
        if (!staged.renameTo(file)) {
            staged.delete()
            return null
        }
        total += size
        trim(keep = file)
        return file
    }

    private fun files(): List<File> =
        dir.listFiles()?.filter { it.isDirectory && !it.name.startsWith(".") }?.flatMap { d -> d.listFiles()?.filter { it.isFile && !it.name.startsWith(".") }.orEmpty() }.orEmpty()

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
