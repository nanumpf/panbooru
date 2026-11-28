#pragma once

// Small helpers shared by the library item sources. Internal to src/backend/library.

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

/// Rolls back unless `commit()` succeeded.
class Transaction
{
public:
    explicit Transaction(QSqlDatabase &db) : m_db(db), m_open(db.transaction()) {}
    ~Transaction()
    {
        if (m_open)
            m_db.rollback();
    }
    bool commit()
    {
        if (!m_open)
            return false;
        m_open = false;
        return m_db.commit();
    }
    bool started() const { return m_open; }

private:
    QSqlDatabase &m_db;
    bool m_open;
};

} // namespace panbooru::backend::library
