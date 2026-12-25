#pragma once

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QtLogging>

/// Small SQL helpers for the collection services. Only ever called with the DbThread connection.
namespace panbooru::backend::collection
{

/// Prepares and executes `sql` with positional binds. Failures are logged (statement text only,
/// never bound values) and leave the query inactive.
inline QSqlQuery exec(QSqlDatabase &db, const QString &sql, const QVariantList &binds = {})
{
    QSqlQuery q(db);
    q.prepare(sql);
    for (const QVariant &bind : binds)
        q.addBindValue(bind);
    if (!q.exec())
        qWarning("collection sql failed: %s (%s)", qPrintable(q.lastError().text()),
                 qPrintable(sql.left(80)));
    return q;
}

/// Whether the statement failed (a full disk), which `numRowsAffected` doesn't tell apart from one
/// that changed nothing.
inline bool failed(const QSqlQuery &q)
{
    return q.lastError().isValid();
}

/// A bindable NULL-able string: null strings bind as SQL NULL.
inline QVariant nullable(const QString &value)
{
    return value.isNull() ? QVariant(QMetaType::fromType<QString>()) : QVariant(value);
}

/// `?, ?, ?` for `count` binds.
inline QString placeholders(qsizetype count)
{
    QString out;
    for (qsizetype i = 0; i < count; ++i)
        out += i ? QStringLiteral(", ?") : QStringLiteral("?");
    return out;
}

} // namespace panbooru::backend::collection
