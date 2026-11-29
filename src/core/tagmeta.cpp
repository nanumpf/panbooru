#include "core/tagmeta.h"

#include <QCollator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>

#include <algorithm>
#include <cmath>

namespace panbooru::core
{

QHash<QString, TagMeta> TagMetaCache::read(const QStringList &names) const
{
    QHash<QString, TagMeta> next;
    for (const QString &name : names) {
        const auto found = m_cache.constFind(name);
        if (found != m_cache.constEnd())
            next.insert(name, *found);
    }
    return next;
}

QStringList TagMetaCache::missing(const QStringList &names) const
{
    QStringList out;
    for (const QString &name : names) {
        if (!name.isEmpty() && !m_cache.contains(name))
            out.append(name);
    }
    return out;
}

void TagMetaCache::write(const QList<TagRow> &tags)
{
    for (const TagRow &tag : tags) {
        if (tag.name.isEmpty())
            continue;
        m_cache.insert(tag.name, {tag.category, tag.count});
    }
}

QList<QStringList> TagMetaCache::planFetch(const QStringList &names)
{
    QStringList fresh;
    QSet<QString> seen;
    for (const QString &name : missing(names)) {
        if (seen.contains(name))
            continue;
        seen.insert(name);
        if (!m_inflight.contains(name))
            fresh.append(name);
    }
    QList<QStringList> batches;
    for (qsizetype at = 0; at < fresh.size(); at += tagBatchSize) {
        const QStringList batch = fresh.mid(at, tagBatchSize);
        for (const QString &name : batch)
            m_inflight.insert(name);
        batches.append(batch);
    }
    return batches;
}

bool TagMetaCache::hasInflight(const QStringList &names) const
{
    return std::any_of(names.cbegin(), names.cend(), [this](const QString &name) {
        return !name.isEmpty() && !m_cache.contains(name) && m_inflight.contains(name);
    });
}

void TagMetaCache::finishBatch(const QStringList &names)
{
    for (const QString &name : names)
        m_inflight.remove(name);
}

QByteArray tagsRequestBody(const QStringList &names)
{
    QJsonObject body;
    body.insert(QStringLiteral("names"), QJsonArray::fromStringList(names));
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QList<TagRow> parseTagsResponse(const QByteArray &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    const QJsonArray tags = doc.object()
                                .value(QStringLiteral("data"))
                                .toObject()
                                .value(QStringLiteral("tags"))
                                .toArray();
    QList<TagRow> rows;
    for (const QJsonValue &value : tags) {
        const QJsonObject tag = value.toObject();
        rows.push_back({tag.value(QStringLiteral("name")).toString(),
                     tag.value(QStringLiteral("category")).toString(),
                     tag.value(QStringLiteral("count")).toDouble()});
    }
    return rows;
}

const QList<std::pair<QString, QString>> &tagGroupOrder()
{
    static const QList<std::pair<QString, QString>> order = {
        {QStringLiteral("artist"), QStringLiteral("Artist")},
        {QStringLiteral("character"), QStringLiteral("Character")},
        {QStringLiteral("copyright"), QStringLiteral("Copyright")},
        {QStringLiteral("metadata"), QStringLiteral("Metadata")},
        {QStringLiteral("general"), QStringLiteral("General")},
        {QStringLiteral("deprecated"), QStringLiteral("Deprecated")},
    };
    return order;
}

QString tagDisplayName(const QString &name)
{
    QString display = name;
    return display.replace(QLatin1Char('_'), QLatin1Char(' '));
}

QList<TagGroup> groupTags(const QStringList &names, const QHash<QString, TagMeta> &known)
{
    const auto &order = tagGroupOrder();
    QHash<QString, QList<GroupedTag>> buckets;
    for (const QString &name : names) {
        const auto meta = known.constFind(name);
        QString category = meta == known.constEnd() ? QString() : meta->category;
        const bool valid = std::any_of(order.cbegin(), order.cend(),
                                       [&](const auto &entry) { return entry.first == category; });
        if (!valid)
            category = QStringLiteral("general");
        std::optional<double> count;
        if (meta != known.constEnd() && std::isfinite(meta->count))
            count = meta->count;
        buckets[category].push_back({name, tagDisplayName(name), count});
    }
    const QCollator collator{QLocale(QLocale::English)};
    QList<TagGroup> groups;
    for (const auto &[category, label] : order) {
        QList<GroupedTag> tags = buckets.value(category);
        if (tags.isEmpty())
            continue;
        std::stable_sort(tags.begin(), tags.end(), [&](const GroupedTag &a, const GroupedTag &b) {
            return collator.compare(a.name, b.name) < 0;
        });
        groups.push_back({category, label, tags});
    }
    return groups;
}

} // namespace panbooru::core
