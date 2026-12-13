#include "notesstore.h"

#include "sqlutil.h"

#include <QJsonDocument>

namespace panbooru::backend::library
{

std::optional<QJsonArray> storedNotes(QSqlDatabase &db, const QString &itemId)
{
    const QVariant text =
        scalar(db, QStringLiteral("select notes from post_notes where item_id = ?"), {itemId});
    if (!text.isValid())
        return std::nullopt;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toString().toUtf8());
    if (!doc.isArray())
        return std::nullopt;
    return doc.array();
}

bool storeNotes(QSqlDatabase &db, const QString &itemId, const QJsonArray &notes, qint64 now)
{
    const QString text = QString::fromUtf8(QJsonDocument(notes).toJson(QJsonDocument::Compact));
    return run(db,
               QStringLiteral("insert or ignore into post_notes (item_id, notes, fetched_at) "
                              "values (?, ?, ?)"),
               {itemId, text, now});
}

QString remoteIdOfItem(QSqlDatabase &db, const QString &itemId)
{
    // Notes come from Gelbooru: an item of another source has no Gelbooru post id.
    return scalar(db,
                  QStringLiteral("select remote_id from saved_items where id = ? and source = "
                                 "'gelbooru'"),
                  {itemId})
        .toString();
}

} // namespace panbooru::backend::library
