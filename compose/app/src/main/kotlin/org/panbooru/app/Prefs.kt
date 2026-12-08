package org.panbooru.app

import android.content.Context
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map

enum class SearchBarPosition { Top, Bottom }

private val Context.prefsStore by preferencesDataStore("prefs")

/** UI preferences (src/app/prefs.h): rowHeight 110..300, default 190; search bar Top/Bottom, default Bottom. */
class Prefs(context: Context) {
    private val store = context.applicationContext.prefsStore

    val rowHeight: Flow<Int> = store.data.map { (it[ROW_HEIGHT] ?: DEFAULT_ROW_HEIGHT).coerceIn(MIN_ROW_HEIGHT, MAX_ROW_HEIGHT) }

    suspend fun setRowHeight(value: Int) {
        store.edit { it[ROW_HEIGHT] = value.coerceIn(MIN_ROW_HEIGHT, MAX_ROW_HEIGHT) }
    }

    val searchBarPosition: Flow<SearchBarPosition> = store.data.map { p ->
        SearchBarPosition.entries.firstOrNull { it.name == p[SEARCH_BAR] } ?: SearchBarPosition.Bottom
    }

    suspend fun setSearchBarPosition(value: SearchBarPosition) {
        store.edit { it[SEARCH_BAR] = value.name }
    }

    companion object {
        const val MIN_ROW_HEIGHT = 110
        const val MAX_ROW_HEIGHT = 300
        const val DEFAULT_ROW_HEIGHT = 190
        private val ROW_HEIGHT = intPreferencesKey("rowHeight")
        private val SEARCH_BAR = stringPreferencesKey("searchBarPosition")
    }
}
