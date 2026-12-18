#include "notesstore.h"

#include "sqlutil.h"
#include "core/postkey.h"

#include <QJsonDocument>
#include <QSqlQuery>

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

QString postKeyOfItem(QSqlDatabase &db, const QString &itemId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select source, remote_id from saved_items where id = ?"));
    q.addBindValue(itemId);
    if (!q.exec() || !q.next())
        return {};
    return core::PostKey{q.value(0).toString(), q.value(1).toString()}.toString();
}

} // namespace panbooru::backend::library
