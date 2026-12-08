package org.panbooru.store

import androidx.sqlite.SQLiteConnection
import androidx.sqlite.SQLiteStatement

private fun SQLiteStatement.bindAll(args: Array<out Any?>) {
    args.forEachIndexed { i, a ->
        val index = i + 1
        when (a) {
            null -> bindNull(index)
            is String -> bindText(index, a)
            is Int -> bindLong(index, a.toLong())
            is Long -> bindLong(index, a)
            is Boolean -> bindLong(index, if (a) 1L else 0L)
            is Double -> bindDouble(index, a)
            is ByteArray -> bindBlob(index, a)
            else -> throw IllegalArgumentException("Unsupported SQL argument: ${a::class.java.name}")
        }
    }
}

/** Runs [sql] once with positional [args] (`?`), ignoring any rows. */
fun SQLiteConnection.exec(sql: String, vararg args: Any?) {
    prepare(sql).use { st ->
        st.bindAll(args)
        st.step()
    }
}

/** Runs [sql] with positional [args] and maps every row with [row]. */
fun <T> SQLiteConnection.query(sql: String, vararg args: Any?, row: (SQLiteStatement) -> T): List<T> =
    prepare(sql).use { st ->
        st.bindAll(args)
        val out = ArrayList<T>()
        while (st.step()) out.add(row(st))
        out
    }

/** `BEGIN IMMEDIATE` ... `COMMIT`; rolls back and rethrows when [block] throws. */
fun <T> SQLiteConnection.transaction(block: () -> T): T {
    exec("BEGIN IMMEDIATE")
    val result = try {
        block()
    } catch (t: Throwable) {
        try {
            exec("ROLLBACK")
        } catch (rollback: Throwable) {
            t.addSuppressed(rollback)
        }
        throw t
    }
    exec("COMMIT")
    return result
}

/** Calls [block] with [ids] in slices of at most [size], for `in (...)` lists. */
fun inChunks(ids: List<String>, size: Int = 500, block: (List<String>) -> Unit) {
    require(size > 0)
    ids.chunked(size).forEach(block)
}
