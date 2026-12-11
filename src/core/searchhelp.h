#pragma once

#include "core/querytokens.h"

#include <QList>
#include <QString>

namespace panbooru::core
{

/// The "Search help" panel's data: example queries with their meaning, and the helper that puts
/// one into a search field.

enum class SearchHelpWhere {
    Both,
    Explore, ///< only the Gelbooru search (Explore)
    Local,   ///< only the local search (Favorites, albums)
};

struct SearchHelpEntry {
    QString group;   ///< "Tags" or "Filters"
    QString example; ///< text put into the field
    QString meaning;
    SearchHelpWhere where = SearchHelpWhere::Both;
};

/// Every entry, in display order.
QList<SearchHelpEntry> searchHelpEntries();
/// The entries for one place: Both plus Local (`local`) or Both plus Explore.
QList<SearchHelpEntry> searchHelpEntries(bool local);
/// The closing note for one place.
QString searchHelpNote(bool local);

/// `text` with `example` and one trailing space appended; exactly one space separates it from
/// existing text (trailing whitespace of `text` collapses to one space). Cursor at the end.
QueryEdit appendQueryExample(const QString &text, const QString &example);

} // namespace panbooru::core
