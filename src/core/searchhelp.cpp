#include "core/searchhelp.h"

namespace panbooru::core
{

QList<SearchHelpEntry> searchHelpEntries()
{
    using W = SearchHelpWhere;
    const auto e = [](const char *group, const char *example, const char *meaning, W where) {
        return SearchHelpEntry{QString::fromLatin1(group), QString::fromLatin1(example),
                               QString::fromLatin1(meaning), where};
    };
    return {
        e("Tags", "blue_hair smile", "Posts with both tags", W::Both),
        e("Tags", "-hat", "Posts without this tag", W::Both),
        e("Tags", "{cat ~ dog}", "Posts with either tag", W::Both),
        e("Tags", "{cat ~ -dog}", "Posts with cat, or without dog", W::Both),
        e("Tags", "*_hair", "Any tag ending in _hair", W::Both),
        e("Filters", "rating:g", "General only; also s, q and e", W::Both),
        e("Filters", "score:>=50", "Score of 50 or more", W::Both),
        e("Filters", "width:>=1920", "At least 1920 pixels wide; height: works the same", W::Both),
        e("Filters", "id:>1000", "Post id above 1000", W::Both),
        e("Filters", "md5:abc*", "File hash starting with abc", W::Local),
        e("Filters", "date:2024-05", "Posted in May 2024", W::Explore),
        e("Filters", "date:2024-05..2024-07", "Posted from May to July 2024", W::Explore),
        e("Filters", "sort:random", "Random order", W::Explore),
    };
}

QList<SearchHelpEntry> searchHelpEntries(bool local)
{
    const SearchHelpWhere other = local ? SearchHelpWhere::Explore : SearchHelpWhere::Local;
    QList<SearchHelpEntry> out;
    for (const SearchHelpEntry &entry : searchHelpEntries())
        if (entry.where != other)
            out.append(entry);
    return out;
}

QString searchHelpNote(bool local)
{
    return local ? QStringLiteral("date:, sort:, user: and similar are not available here.")
                 : QStringLiteral("Filters cannot go inside { } groups.");
}

QueryEdit appendQueryExample(const QString &text, const QString &example)
{
    qsizetype end = text.size();
    while (end > 0 && text.at(end - 1).isSpace())
        --end;
    QString out = text.left(end);
    if (!out.isEmpty())
        out += u' ';
    out += example + u' ';
    return {out, int(out.size())};
}

} // namespace panbooru::core
