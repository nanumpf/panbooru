#include "downloadmanifest.h"

#include "core/postkey.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

namespace panbooru::core
{

namespace
{
QString key(const DownloadedPost &post)
{
    return post.source + u'\n' + post.id;
}

QString textOf(const QJsonValue &value)
{
    if (value.isDouble())
        return QString::number(value.toInteger());
    return value.toString();
}

bool plainFileName(const QString &name)
{
    return !name.isEmpty() && !name.contains(u'/') && !name.contains(u'\\') &&
           name != QLatin1String(".") && name != QLatin1String("..");
}

QJsonObject postJson(const DownloadedPost &p)
{
    QJsonObject tags;
    for (const auto &category : p.tags)
        tags.insert(category.first, QJsonArray::fromStringList(category.second));
    QJsonObject o{{"source", p.source}, {"id", p.id},         {"md5", p.md5},
            {"sha256", p.sha256}, {"size", p.size},     {"mime", p.mime},
            {"width", p.width},   {"height", p.height}, {"rating", p.rating},
            {"score", p.score},   {"tags", tags},       {"page", postPageUrl({p.source, p.id})},
            {"file", p.file},     {"sidecars", QJsonArray::fromStringList(p.sidecars)}};
    if (p.embedded)
        o.insert(QStringLiteral("embedded"), true);
    return o;
}

QStringList strings(const QJsonValue &value)
{
    QStringList out;
    for (const QJsonValue &v : value.toArray())
        if (v.isString())
            out << v.toString();
    return out;
}

/// Category order of DownloadedPost::tags: the known ones first, then the rest by name.
QList<QPair<QString, QStringList>> tagsFrom(const QJsonObject &tags)
{
    static const QStringList order{QStringLiteral("artist"), QStringLiteral("character"),
                                   QStringLiteral("copyright"), QStringLiteral("meta"),
                                   QStringLiteral("general")};
    QList<QPair<QString, QStringList>> out;
    for (const QString &category : order)
        if (tags.contains(category) && !strings(tags.value(category)).isEmpty())
            out.append({category, strings(tags.value(category))});
    for (const QString &category : tags.keys())
        if (!order.contains(category) && !strings(tags.value(category)).isEmpty())
            out.append({category, strings(tags.value(category))});
    return out;
}
} // namespace

QByteArray downloadManifestJson(const DownloadManifest &manifest)
{
    QJsonArray posts;
    for (const DownloadedPost &p : manifest.posts)
        posts.append(postJson(p));
    const QJsonObject o{{"format", QString::fromLatin1(kDownloadManifestFormat)},
                        {"name", manifest.name},
                        {"search", manifest.search},
                        {"posts", posts}};
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

std::optional<DownloadManifest> parseDownloadManifest(const QByteArray &json, QString *error)
{
    auto fail = [error](const QString &message) -> std::optional<DownloadManifest> {
        if (error)
            *error = message;
        return std::nullopt;
    };
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return fail(QStringLiteral("The manifest is not readable"));
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("format")).toString() != QLatin1String(kDownloadManifestFormat))
        return fail(QStringLiteral("The manifest is not a Panbooru download"));
    if (o.contains(QStringLiteral("credentials")) || o.contains(QStringLiteral("sessions")))
        return fail(QStringLiteral("The manifest carries data it must not have"));
    DownloadManifest m;
    m.name = o.value(QStringLiteral("name")).toString();
    m.search = o.value(QStringLiteral("search")).toObject();
    for (const QJsonValue &v : o.value(QStringLiteral("posts")).toArray()) {
        const QJsonObject p = v.toObject();
        DownloadedPost post;
        post.source = p.value(QStringLiteral("source")).toString(QStringLiteral("gelbooru"));
        post.id = textOf(p.value(QStringLiteral("id")));
        post.file = p.value(QStringLiteral("file")).toString();
        if (post.id.isEmpty())
            return fail(QStringLiteral("A post in the manifest has no id"));
        if (!plainFileName(post.file))
            return fail(QStringLiteral("A post in the manifest has no usable file name"));
        post.md5 = p.value(QStringLiteral("md5")).toString();
        post.sha256 = p.value(QStringLiteral("sha256")).toString();
        post.size = p.value(QStringLiteral("size")).toInteger();
        post.embedded = p.value(QStringLiteral("embedded")).toBool();
        post.mime = p.value(QStringLiteral("mime")).toString();
        post.width = p.value(QStringLiteral("width")).toDouble();
        post.height = p.value(QStringLiteral("height")).toDouble();
        post.rating = p.value(QStringLiteral("rating")).toString();
        post.score = p.value(QStringLiteral("score")).toDouble();
        post.tags = tagsFrom(p.value(QStringLiteral("tags")).toObject());
        for (const QString &s : strings(p.value(QStringLiteral("sidecars"))))
            if (plainFileName(s))
                post.sidecars << s;
        m.posts.append(post);
    }
    return m;
}

DownloadManifest mergeManifests(const DownloadManifest &older, const DownloadManifest &newer)
{
    DownloadManifest out;
    out.name = newer.name;
    out.search = newer.search;
    QHash<QString, qsizetype> index;
    for (const DownloadedPost &p : older.posts) {
        index.insert(key(p), out.posts.size());
        out.posts.append(p);
    }
    for (const DownloadedPost &p : newer.posts) {
        const auto it = index.constFind(key(p));
        if (it != index.cend()) {
            out.posts[*it] = p;
        } else {
            index.insert(key(p), out.posts.size());
            out.posts.append(p);
        }
    }
    return out;
}

} // namespace panbooru::core
