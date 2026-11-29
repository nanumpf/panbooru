#pragma once

// Safe mode in SQL (docs/SAFE-MODE-PLAN.md). Internal to src/backend/library. Every predicate here
// agrees with `core::isSafeRating`: only a General rating is safe, everything else (also an empty
// or missing rating, or a snapshot that is not valid JSON) is not.

#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QStringList>

namespace panbooru::backend::library
{

/// SQL that is true when the post snapshot row `alias` (a `post_snapshots` row) is rated General.
inline QString safeSnapshotSql(const QString &alias = QStringLiteral("post_snapshots"))
{
    return QStringLiteral("(case when json_valid(%1.snapshot) then lower(trim(coalesce("
                          "json_extract(%1.snapshot, '$.rating'), ''))) else '' end = 'general')")
        .arg(alias);
}

/// SQL that is true when the saved item whose id is the expression `itemIdExpr` is rated General.
inline QString safeItemSql(const QString &itemIdExpr)
{
    return QStringLiteral("exists (select 1 from saved_items si_safe join post_snapshots ps_safe on "
                          "ps_safe.id = si_safe.snapshot_id where si_safe.id = %1 and %2)")
        .arg(itemIdExpr, safeSnapshotSql(QStringLiteral("ps_safe")));
}

/// True when the saved item exists and is rated General.
inline bool isSafeItem(QSqlDatabase &db, const QString &itemId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select 1 where ") + safeItemSql(QStringLiteral("?")));
    q.addBindValue(itemId);
    return q.exec() && q.next();
}

/// The ids among `itemIds` that are saved items rated General.
inline QSet<QString> safeItemIds(QSqlDatabase &db, const QStringList &itemIds)
{
    QSet<QString> out;
    for (const QString &id : itemIds)
        if (!id.isEmpty() && !out.contains(id) && isSafeItem(db, id))
            out.insert(id);
    return out;
}

} // namespace panbooru::backend::library
