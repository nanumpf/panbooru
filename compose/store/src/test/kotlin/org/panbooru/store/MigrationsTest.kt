package org.panbooru.store

import org.junit.Assert.assertEquals
import org.junit.Test
import java.io.File
import java.security.MessageDigest

class MigrationsTest {
    private fun qtMigrations(): List<String> {
        val text = File(System.getProperty("qtSourceDir"), "migrations.cpp").readText()
        val found = Regex("""kV(\d+) = R"SQL\((.*?)\)SQL";""", RegexOption.DOT_MATCHES_ALL)
            .findAll(text).toList()
        assertEquals((1..found.size).toList(), found.map { it.groupValues[1].toInt() })
        return found.map { it.groupValues[2] }
    }

    @Test
    fun matchesQtSource() {
        assertEquals(qtMigrations(), Migrations.all.map { it.sql })
        assertEquals((1..7).toList(), Migrations.all.map { it.version })
        assertEquals(7, Migrations.latest)
    }

    @Test
    fun checksumIsSha256OfSql() {
        val sql = qtMigrations()[0]
        val hex = MessageDigest.getInstance("SHA-256").digest(sql.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }
        assertEquals(hex, Migrations.all[0].checksum)
    }
}
