#pragma once

#include <QJsonArray>
#include <QSqlDatabase>
#include <QString>
#include <optional>

namespace panbooru::backend::library
{

// Notes of saved posts (`post_notes`, docs/superpowers/specs/2026-12-13-post-notes-design.md).
// Call on the DB thread.

/// The stored notes of item `itemId` (an empty array when the source had none), or nullopt when
/// none were stored yet.
std::optional<QJsonArray> storedNotes(QSqlDatabase &db, const QString &itemId);

/// Stores the notes of item `itemId` unless some are stored already (the first answer is kept).
/// False only on an SQL error.
bool storeNotes(QSqlDatabase &db, const QString &itemId, const QJsonArray &notes, qint64 now);

/// The Gelbooru post id of saved item `itemId`, empty when the item is unknown or of another
/// source.
QString remoteIdOfItem(QSqlDatabase &db, const QString &itemId);

} // namespace panbooru::backend::library
