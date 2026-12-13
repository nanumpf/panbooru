package org.panbooru.store

import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.io.File
import java.nio.file.Files

class DatabaseTest {
    private lateinit var dir: File
    private lateinit var file: File

    @Before
    fun setUp() {
        dir = Files.createTempDirectory("panbooru-store").toFile()
        file = File(dir, "library.sqlite")
    }

    @After
    fun tearDown() {
        dir.deleteRecursively()
    }

    private fun openOk(): Database = (Database.open(file) as OpenResult.Ok).db

    private fun versions(db: Database): List<Pair<Long, String>> = runBlocking {
        db.read { c ->
            c.query("select version, checksum from schema_migrations order by version") {
                it.getLong(0) to it.getText(1)
            }
        }
    }

    @Test
    fun freshDatabaseMigratesToLatest() = runBlocking {
        val db = openOk()
        assertEquals(Migrations.all.map { it.version.toLong() to it.checksum }, versions(db))
        val tables = db.read { c ->
            c.query("select name from sqlite_master where type = 'table'") { it.getText(0) }
        }
        for (t in listOf("saved_items", "albums", "blacklist_lists", "remote_media")) {
            assertTrue("missing $t", t in tables)
        }
        db.close()
    }

    @Test
    fun reopenIsNoOp() = runBlocking {
        openOk().close()
        val db = openOk()
        assertEquals(9, versions(db).size)
        db.close()
    }

    @Test
    fun newerSchemaIsRefusedUntouched() = runBlocking {
        val first = openOk()
        first.write { it.exec("insert into schema_migrations values (10, 0, 'x')") }
        first.close()
        val before = file.readBytes()
        val result = Database.open(file)
        assertEquals(
            OpenResult.Failed("Library was written by a newer Panbooru (schema 10, this build knows 9)."),
            result,
        )
        assertArrayEquals(before, file.readBytes())
    }

    @Test
    fun unreadableFileIsAFixedMessage() {
        file.writeText("this is not a database, it only says so at some length to fill a page header")
        val result = Database.open(file) as OpenResult.Failed
        // SQLite's own text (paths, error codes) never reaches the UI; the class name goes to the log.
        assertEquals("The library could not be opened.", result.message)
        assertEquals("SQLiteException", result.cause)
    }

    @Test
    fun foreignKeysOn() = runBlocking {
        val db = openOk()
        val e = assertThrows(Exception::class.java) {
            runBlocking {
                db.write { c ->
                    c.exec("insert into album_items (album_id, item_id, added_at) values ('nope', 'nope', 0)")
                }
            }
        }
        assertTrue(e.toString(), e.toString().contains("FOREIGN KEY", ignoreCase = true))
        db.close()
    }

    @Test
    fun readSeesFinishedWrite() = runBlocking {
        val db = openOk()
        db.write { it.exec("insert into remote_media (ref, url, seen_at) values (?, ?, ?)", "r:1", "u", 5L) }
        val seen = db.read { c -> c.query("select url from remote_media where ref = ?", "r:1") { it.getText(0) } }
        assertEquals(listOf("u"), seen)
        db.close()
    }

    @Test
    fun writesAreSerialised() = runBlocking {
        val db = openOk()
        db.write { it.exec("insert into remote_media (ref, url, seen_at) values ('c', 'x', 0)") }
        (1..100).map {
            async {
                db.write { c -> c.transaction { c.exec("update remote_media set seen_at = seen_at + 1 where ref = 'c'") } }
            }
        }.awaitAll()
        val n = db.read { c -> c.query("select seen_at from remote_media where ref = 'c'") { it.getLong(0) } }
        assertEquals(listOf(100L), n)
        db.close()
    }
}
