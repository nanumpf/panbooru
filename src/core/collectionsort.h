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

/// The server-side SQL order fragment (kept for parity with the vectors; the client only sends
/// the sort name). Newest and Oldest differ from the original: they order by upload date
/// (`saved_items.posted_at`, unknown last for Newest) before the id, since ids of different
/// boorus are not comparable.
QString collectionOrder(const QString &sort, const QString &timeColumn, double seed = 0);

} // namespace panbooru::core
