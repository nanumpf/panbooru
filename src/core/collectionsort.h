#pragma once

#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// Port of `collection-sort.ts`: the order for Favorites and albums.
const QStringList &collectionSorts();

/// `value` when it names a collection sort, otherwise `fallback` ("Date added").
QString collectionSort(const QString &value,
                       const QString &fallback = QStringLiteral("Date added"));

/// The SQL order fragment. Newest and Oldest differ from the original: they order by upload date
/// (`saved_items.posted_at`, unknown last for Newest) before the id, since ids of different
/// boorus are not comparable. Random differs too: SQL only orders by id, and the caller then sorts
/// the rows by `randomOrderKey`.
QString collectionOrder(const QString &sort, const QString &timeColumn);

/// A post's place in the Random order of `seed`: ascending, equal keys by id. A mix of the seed and
/// the whole id that never changes between runs, platforms or Qt versions (unlike qHash).
quint64 randomOrderKey(const QString &id, qint64 seed);

} // namespace panbooru::core
