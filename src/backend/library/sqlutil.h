#pragma once

// Small helpers shared by the library item sources. Internal to src/backend/library.

#include <QHash>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>
#include <QVariantList>

namespace panbooru::backend::library
{

/// Runs one statement with positional bindings. Returns the executed query (positioned before the
/// first row); `ok` reports success. Failures are logged by Qt's SQL driver warning.
inline bool run(QSqlDatabase &db, const QString &sql, const QVariantList &args = {},
                QSqlQuery *keep = nullptr)
{
    QSqlQuery q(db);
    q.prepare(sql);
    for (const QVariant &v : args)
        q.addBindValue(v);
    const bool ok = q.exec();
    if (keep)
        *keep = std::move(q);
    return ok;
}

/// First column of the first row, or a null variant.
inline QVariant scalar(QSqlDatabase &db, const QString &sql, const QVariantList &args = {})
{
    QSqlQuery q(db);
    if (!run(db, sql, args, &q) || !q.next())
        return {};
    return q.value(0);
}

inline bool exists(QSqlDatabase &db, const QString &sql, const QVariantList &args = {})
{
    return scalar(db, sql, args).isValid();
}

/// Rolls back unless `commit()` succeeded, also when it failed. Nests: inside an open `Transaction`
/// on the same connection (and thread) it becomes a SAVEPOINT, so a service can apply several
/// library writes atomically (collection imports commit a page and its cursor together).
class Transaction
{
public:
    explicit Transaction(QSqlDatabase &db) : m_db(db)
    {
        int &depth = depthOf(db);
        if (depth == 0) {
            m_open = db.transaction();
        } else {
            m_savepoint = QStringLiteral("pb_sp_%1").arg(depth);
            m_open = QSqlQuery(db).exec(QStringLiteral("savepoint ") + m_savepoint);
        }
        if (m_open)
            ++depth;
    }
    ~Transaction() { rollback(); }
    /// False when nothing was stored: files the transaction released must stay then.
    bool commit()
    {
        if (!m_open)
            return false;
        if (!(m_savepoint.isEmpty()
                  ? m_db.commit()
                  : QSqlQuery(m_db).exec(QStringLiteral("release ") + m_savepoint))) {
            rollback(); // SQLite may have left it open, which would block the next one
            return false;
        }
        m_open = false;
        --depthOf(m_db);
        return true;
    }
    bool started() const { return m_open; }

private:
    void rollback()
    {
        if (!m_open)
            return;
        m_open = false;
        --depthOf(m_db);
        if (m_savepoint.isEmpty()) {
            m_db.rollback();
        } else {
            QSqlQuery(m_db).exec(QStringLiteral("rollback to ") + m_savepoint);
            QSqlQuery(m_db).exec(QStringLiteral("release ") + m_savepoint);
        }
    }
    static int &depthOf(const QSqlDatabase &db)
    {
        thread_local QHash<QString, int> depths;
        return depths[db.connectionName()];
    }
    QSqlDatabase &m_db;
    QString m_savepoint;
    bool m_open = false;
};

} // namespace panbooru::backend::library
