#pragma once

#include <QList>
#include <QSqlDatabase>
#include <QString>

namespace panbooru::store
{

struct Migration {
    int version;
    QString sql; ///< Statements separated by ";\n".
};

const QList<Migration> &migrations();
int latestVersion();

/// Applies pending migrations in one transaction each. Refuses a database whose schema version is
/// newer than this build (returns false with `error` set).
bool migrate(QSqlDatabase &db, QString *error = nullptr);

} // namespace panbooru::store
