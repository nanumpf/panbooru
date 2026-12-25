#include "backend/library/coverstate.h"

#include "backend/library/collectionsql.h"
#include "backend/library/itemjson.h"
#include "core/postkey.h"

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
        src = QStringLiteral("/api/library/cover-previews/") +
              QString::fromLatin1(QUrl::toPercentEncoding(itemId));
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

QString coverPreviewName(const QString &slot)
{
    if (validId(slot))
        return slot;
    const core::PostKey key = core::PostKey::parse(slot);
    if (key.booru == core::kGelbooru || !core::isBooruHost(key.booru) || !validId(key.id))
        return {};
    return key.booru + QLatin1Char('@') + key.id;
}

QString coverPreviewFile(const DataPaths &paths, const QString &itemId)
{
    const QString name = coverPreviewName(itemId);
    if (name.isEmpty())
        return {};
    for (const char *extension : {"webp", "png"}) {
        const QString path = paths.coverPreviews() + QLatin1Char('/') + name + QLatin1Char('.') +
                             QLatin1String(extension);
        if (QFile::exists(path))
            return path;
    }
    return {};
}

CoverContext buildCoverContext(QSqlDatabase &db, const DataPaths &paths, const QStringList &stored,
                               const QStringList &firstItems, const core::BlacklistList &blacklist,
                               const QHash<QString, CoverPost> &posts)
{
    CoverContext context;
    context.known = knownItems(db, stored + firstItems);
    context.blacklisted = library::blacklistedItems(db, context.known, blacklist);
    for (const QString &id : stored) {
        if (id.isNull() || context.known.contains(id) || context.previews.contains(id))
            continue;
        const auto post = posts.constFind(id);
        const bool tagged = post != posts.constEnd();
        if (tagged && !core::matchingTag(blacklist, post->tags, post->rating).isEmpty())
            context.blacklisted.insert(id);
        if (coverPreviewFile(paths, id).isEmpty())
            continue;
        context.previews.insert(id);
        // Without the post's tags, which went with it, nothing says it does not match.
        if (!tagged && !blacklist.isEmpty())
            context.blacklisted.insert(id);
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

bool writeManualCover(QSqlDatabase &db, CoverTable table, const QString &id,
                      const std::array<QString, 4> &slotIds, qint64 now)
{
    return !failed(exec(
        db,
        QStringLiteral("update %1 set cover_saved = 1, cover_primary = ?, cover_support_1 = ?, "
                       "cover_support_2 = ?, cover_support_3 = ?, updated_at = ? where id = ?")
            .arg(QLatin1String(tableName(table))),
        {nullable(slotIds[0]), nullable(slotIds[1]), nullable(slotIds[2]), nullable(slotIds[3]), now, id}));
}

bool writeCoverPreview(const DataPaths &paths, const QString &itemId, const cover::Candidate &image,
                       int edge)
{
    const QString name = coverPreviewName(itemId);
    if (name.isEmpty() || !coverPreviewFile(paths, itemId).isEmpty())
        return false;
    const QImage preview = cover::makePreview(image, edge);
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
        writer.setQuality(edge > cover::previewEdge ? 90 : 100); // 100: lossless
    if (!writer.write(preview)) {
        QFile::remove(temp);
        return false;
    }
    const QString target = paths.coverPreviews() + QLatin1Char('/') + name + QLatin1Char('.') +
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
                    referenced.insert(coverPreviewName(q.value(i).toString()));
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
