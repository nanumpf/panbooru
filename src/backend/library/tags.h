#pragma once

#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

namespace panbooru::backend::library
{

/// The `source_tags` cache: tag name -> category (and post count) per source. Fetching from the
/// source belongs to the source service; it calls these to persist and to read the cache.

/// Categories stay fresh for a day (the spec leaves the TTL open).
constexpr qint64 kTagMetaTtlMs = 24 * 60 * 60 * 1000;

struct TagCategory {
    QString name;
    QString category;
    int count = 0;
};

struct CachedTag : TagCategory {
    qint64 fetchedAt = 0;
    bool fresh(qint64 now) const { return now - fetchedAt <= kTagMetaTtlMs; }
};

/// Upserts tags (empty names skipped) in one transaction.
void refreshTagCategories(QSqlDatabase &db, const QString &source, const QList<TagCategory> &tags,
                          qint64 now);

/// Cached rows for `names` (unknown names are absent), in chunks so any list size works.
QList<CachedTag> readCachedTags(QSqlDatabase &db, const QString &source, const QStringList &names);

/// Every distinct tag name in the snapshots of `source` (to refresh saved tags' categories).
QStringList savedTagNames(QSqlDatabase &db, const QString &source);

} // namespace panbooru::backend::library
