package org.panbooru.store

import androidx.sqlite.SQLiteConnection
import androidx.sqlite.driver.bundled.BundledSQLiteDriver
import androidx.sqlite.driver.bundled.SQLITE_OPEN_CREATE
import androidx.sqlite.driver.bundled.SQLITE_OPEN_READONLY
import androidx.sqlite.driver.bundled.SQLITE_OPEN_READWRITE
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import java.io.File
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

sealed interface OpenResult {
    data class Ok(val db: Database) : OpenResult
    /**
     * [message] is for the UI. [cause] is the class name of the error behind it, for the redacted
     * log (null for the newer-schema refusal); SQLite's own text is never kept, it may hold paths.
     */
    data class Failed(val message: String, val cause: String? = null) : OpenResult
}

/**
 * The library database: one writer connection and one read-only connection, each used only from
 * its own single thread (the Qt app's `DbThread`). Nothing here runs SQL on the caller's thread.
 */
class Database private constructor(
    private val writerExecutor: ExecutorService,
    private val readerExecutor: ExecutorService,
) {
    private val writerDispatcher: CoroutineDispatcher = writerExecutor.asCoroutineDispatcher()
    private val readerDispatcher: CoroutineDispatcher = readerExecutor.asCoroutineDispatcher()
    private lateinit var writer: SQLiteConnection
    private lateinit var reader: SQLiteConnection

    /** Runs [block] on the writer thread. */
    suspend fun <T> write(block: (SQLiteConnection) -> T): T =
        withContext(writerDispatcher) { block(writer) }

    /** Runs [block] on the reader thread. It sees every finished [write] and must not write. */
    suspend fun <T> read(block: (SQLiteConnection) -> T): T =
        withContext(readerDispatcher) { block(reader) }

    fun close() {
        runBlocking(readerDispatcher) { runCatching { reader.close() } }
        runBlocking(writerDispatcher) { runCatching { writer.close() } }
        readerExecutor.shutdown()
        writerExecutor.shutdown()
    }

    companion object {
        private const val BUSY_TIMEOUT_MS = 5000

        /** What the UI says when the database could not be opened or migrated. */
        const val OPEN_FAILED = "The library could not be opened."

        /**
         * Creates [file]'s directory and database, migrates it and returns it. Blocks: call it off
         * the main thread.
         */
        fun open(file: File): OpenResult {
            file.absoluteFile.parentFile?.mkdirs()
            val db = Database(namedSingleThread("panbooru-db"), namedSingleThread("panbooru-db-read"))
            try {
                val driver = BundledSQLiteDriver()
                val refused = runBlocking(db.writerDispatcher) {
                    db.writer = driver.open(file.path, SQLITE_OPEN_READWRITE or SQLITE_OPEN_CREATE)
                    applyPragmas(db.writer, writer = true)
                    migrate(db.writer)
                }
                if (refused != null) {
                    db.close()
                    return OpenResult.Failed(refused)
                }
                runBlocking(db.readerDispatcher) {
                    db.reader = driver.open(file.path, SQLITE_OPEN_READONLY)
                    applyPragmas(db.reader, writer = false)
                }
                return OpenResult.Ok(db)
            } catch (t: Throwable) {
                db.close()
                return OpenResult.Failed(OPEN_FAILED, t.javaClass.simpleName)
            }
        }

        private fun namedSingleThread(name: String): ExecutorService =
            Executors.newSingleThreadExecutor { r -> Thread(r, name).apply { isDaemon = true } }

        // Pragmas of openConnection() in src/store/dbthread.cpp.
        private fun applyPragmas(c: SQLiteConnection, writer: Boolean) {
            c.exec("pragma busy_timeout = $BUSY_TIMEOUT_MS")
            c.exec("pragma foreign_keys = on")
            c.exec("pragma mmap_size = 268435456")
            c.exec("pragma cache_size = -32000")
            c.exec("pragma temp_store = memory")
            if (writer) {
                c.exec("pragma journal_mode = wal")
                c.exec("pragma synchronous = normal")
            }
        }

        /** Applies pending migrations. Returns the refusal message for a newer schema, else null. */
        private fun migrate(c: SQLiteConnection): String? {
            c.exec(
                "create table if not exists schema_migrations (version integer primary key, " +
                    "applied_at integer not null, checksum text not null)",
            )
            val current = c.query("select coalesce(max(version), 0) from schema_migrations") {
                it.getLong(0).toInt()
            }.first()
            if (current > Migrations.latest) {
                return "Library was written by a newer Panbooru (schema $current, this build " +
                    "knows ${Migrations.latest})."
            }
            for (m in Migrations.all) {
                if (m.version <= current) continue
                c.transaction {
                    // Statements are split on ";\n", as the Qt app does.
                    for (stmt in m.sql.split(";\n")) {
                        val trimmed = stmt.trim()
                        if (trimmed.isNotEmpty()) c.exec(trimmed)
                    }
                    c.exec(
                        "insert into schema_migrations (version, applied_at, checksum) values (?, ?, ?)",
                        m.version, System.currentTimeMillis(), m.checksum,
                    )
                }
            }
            return null
        }
    }
}
