#include "backend/library/coverstate.h"

#include "backend/library/collectionsql.h"
#include "backend/library/itemjson.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QUuid>

namespace panbooru::backend::collection
{
namespace
{

bool validId(const QString &id)
{
    static const QRegularExpression word(QStringLiteral(R"(^[A-Za-z0-9_-]+\z)"));
    return word.match(id).hasMatch();
}

QJsonObject itemView(const QString &itemId, const CoverContext &context)
{
    const bool available = context.known.contains(itemId);
    QJsonValue src = QJsonValue::Null;
    if (available)
        src = QStringLiteral("/api/library/originals/") +
              QString::fromLatin1(QUrl::toPercentEncoding(itemId));
    else if (context.previews.contains(itemId))
        src = context.previews.value(itemId);
    return {{"itemId", itemId},
            {"available", available},
            {"src", src},
            {"blacklisted", context.blacklisted.contains(itemId)}};
}

} // namespace

QSet<QString> knownItems(QSqlDatabase &db, const QStringList &ids)
{
    const QStringList unique = QStringList(QSet<QString>(ids.begin(), ids.end()).values());
    QSet<QString> found;
    for (qsizetype start = 0; start < unique.size(); start += 400) {
        const QStringList chunk = unique.mid(start, 400);
        QVariantList binds;
        for (const QString &id : chunk)
            binds.append(id);
        QSqlQuery q = exec(db,
                           "select id from saved_items where id in (" +
                               placeholders(chunk.size()) + ")",
                           binds);
        while (q.next())
            found.insert(q.value(0).toString());
    }
    return found;
}

QString coverPreviewFile(const DataPaths &paths, const QString &itemId)
{
    if (!validId(itemId))
        return {};
    for (const char *extension : {"webp", "png"}) {
        const QString path = paths.coverPreviews() + QLatin1Char('/') + itemId + QLatin1Char('.') +
                             QLatin1String(extension);
        if (QFile::exists(path))
            return path;
    }
    return {};
}

CoverContext buildCoverContext(QSqlDatabase &db, const DataPaths &paths, const QStringList &stored,
                               const QStringList &firstItems, const core::BlacklistList &blacklist)
{
    CoverContext context;
    context.known = knownItems(db, stored + firstItems);
    if (!blacklist.isEmpty()) {
        const core::BlacklistMatcher matcher(blacklist);
        for (const QString &id : context.known) {
            library::SavedRow row;
            if (!library::loadSavedRow(db, id, &row))
                continue;
            QStringList tags;
            for (const QJsonValue &tag : row.snapshot.value(QLatin1String("tags")).toArray())
                tags.append(tag.toString());
            if (!matcher.match(tags, row.snapshot.value(QLatin1String("rating")).toString())
                     .isEmpty())
                context.blacklisted.insert(id);
        }
    }
    for (const QString &id : stored) {
        if (id.isNull() || context.known.contains(id) || context.previews.contains(id))
            continue;
        const QString path = coverPreviewFile(paths, id);
        if (path.isEmpty())
            continue;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const char *mime = path.endsWith(QLatin1String(".png")) ? "image/png" : "image/webp";
        context.previews.insert(id, QStringLiteral("data:%1;base64,%2")
                                        .arg(QLatin1String(mime),
                                             QString::fromLatin1(file.readAll().toBase64())));
    }
    return context;
}

QJsonObject presentCover(const CoverColumns &cover, const QString &source,
                         const QStringList &firstItems, const CoverContext &context)
{
    bool anyStored = false;
    for (const QString &slot : cover.slotIds)
        anyStored = anyStored || !slot.isNull();
    const bool useStored = cover.saved || anyStored;
    QJsonArray slotIds;
    for (const QString &slot : cover.slotIds)
        slotIds.append(useStored && !slot.isNull() ? QJsonValue(itemView(slot, context))
                                                 : QJsonValue(QJsonValue::Null));
    QJsonArray first;
    for (const QString &id : firstItems)
        first.append(itemView(id, context));
    return {{"saved", cover.saved},
            {"fallback", useStored ? QJsonValue(QJsonValue::Null) : QJsonValue("first-items")},
            {"fallbackSource", useStored ? QJsonValue(QJsonValue::Null) : QJsonValue(source)},
            {"primaryIndex", 0},
            {"slots", slotIds},
            {"firstItems", first}};
}

void writeManualCover(QSqlDatabase &db, CoverTable table, const QString &id,
                      const std::array<QString, 4> &slotIds, qint64 now)
{
    exec(db,
         QStringLiteral("update %1 set cover_saved = 1, cover_primary = ?, cover_support_1 = ?, "
                        "cover_support_2 = ?, cover_support_3 = ?, updated_at = ? where id = ?")
             .arg(QLatin1String(tableName(table))),
         {nullable(slotIds[0]), nullable(slotIds[1]), nullable(slotIds[2]), nullable(slotIds[3]), now, id});
}

bool writeCoverPreview(const DataPaths &paths, const QString &itemId, const cover::Candidate &image)
{
    if (!validId(itemId) || !coverPreviewFile(paths, itemId).isEmpty())
        return false;
    const QImage preview = cover::makePreview(image);
    if (preview.isNull())
        return false;
    QDir().mkpath(paths.coverPreviews());
    QDir().mkpath(paths.tmp());
    const bool webp = QImageWriter::supportedImageFormats().contains("webp");
    const QString extension = webp ? QStringLiteral("webp") : QStringLiteral("png");
    const QString temp = paths.tmp() + QStringLiteral("/cover-preview-") +
                         QUuid::createUuid().toString(QUuid::Id128);
    QImageWriter writer(temp, extension.toLatin1());
    if (webp)
        writer.setQuality(100); // lossless
    if (!writer.write(preview)) {
        QFile::remove(temp);
        return false;
    }
    const QString target = paths.coverPreviews() + QLatin1Char('/') + itemId + QLatin1Char('.') +
                           extension;
    QFile::remove(target);
    if (!QFile::rename(temp, target)) {
        QFile::remove(temp);
        return false;
    }
    return true;
}

void releaseUnreferencedCoverPreviews(QSqlDatabase &db, const DataPaths &paths)
{
    QDir dir(paths.coverPreviews());
    if (!dir.exists())
        return;
    const QStringList names = dir.entryList({"*.webp", "*.png"}, QDir::Files);
    if (names.isEmpty())
        return;
    QSet<QString> referenced;
    for (const char *table : {"albums", "saved_searches"}) {
        QSqlQuery q = exec(db, QStringLiteral("select cover_primary, cover_support_1, "
                                              "cover_support_2, cover_support_3 from %1")
                                   .arg(QLatin1String(table)));
        while (q.next())
            for (int i = 0; i < 4; ++i)
                if (!q.value(i).isNull())
                    referenced.insert(q.value(i).toString());
    }
    QSqlQuery removals = exec(db, "select album from removal_actions where album is not null");
    while (removals.next()) {
        const QJsonObject album =
            QJsonDocument::fromJson(removals.value(0).toString().toUtf8()).object();
        QStringList held;
        for (const char *slot : {"cover_primary", "cover_support_1", "cover_support_2", "cover_support_3"})
            if (const QString id = album.value(QLatin1String(slot)).toString(); !id.isEmpty())
                held.append(id);
        referenced += QSet<QString>(held.cbegin(), held.cend()) - knownItems(db, held);
    }
    for (const QString &name : names) {
        if (!referenced.contains(QFileInfo(name).completeBaseName()))
            QFile::remove(dir.filePath(name));
    }
}

} // namespace panbooru::backend::collection
