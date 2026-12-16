#pragma once

#include <QList>
#include <QSqlDatabase>
#include <QString>

namespace panbooru::store
{

struct Migration {
    int version;
    QString sql; ///< Statements separated by ";\n".
    /// A data step run after `sql`, in the same transaction (null for schema-only migrations).
    bool (*data)(QSqlDatabase &db, QString *error) = nullptr;
};

const QList<Migration> &migrations();
int latestVersion();

/// Applies pending migrations in one transaction each. Refuses a database whose schema version is
/// newer than this build (returns false with `error` set).
///
/// With `backupDir` set, a library that has migrations pending (and is not new) is first copied to
/// `backupDir/library.v<current>-backup.sqlite` with `VACUUM INTO`, so a migration can be undone by
/// hand. An existing backup of that version is kept. When the copy fails, nothing is migrated.
bool migrate(QSqlDatabase &db, QString *error = nullptr, const QString &backupDir = {});

/// The file `migrate` backs a library at schema `version` up to.
QString backupFileName(int version);

} // namespace panbooru::store
