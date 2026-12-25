#include "gelboorunormalize.h"

#include "core/booruquery.h"
#include "core/playable.h"
#include "core/postkey.h"

#include <QDateTime>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>

namespace panbooru::backend::gelbooru
{

namespace
{

QString str(const QJsonValue &v)
{
    if (v.isString())
        return v.toString();
    if (v.isDouble()) {
        const double d = v.toDouble();
        return d == double(qint64(d)) ? QString::number(qint64(d)) : QString::number(d);
    }
    return {};
}

std::optional<double> num(const QJsonValue &v)
{
    if (v.isDouble())
        return v.toDouble();
    if (v.isString()) {
        bool ok = false;
        const double d = v.toString().trimmed().toDouble(&ok);
        if (ok)
            return d;
    }
    return std::nullopt;
}

QList<QJsonObject> records(const QJsonValue &v)
{
    QList<QJsonObject> out;
    if (v.isArray()) {
        for (const QJsonValue &item : v.toArray())
            if (item.isObject())
                out.append(item.toObject());
    } else if (v.isObject()) {
        out.append(v.toObject());
    }
    return out;
}

QJsonValue number(double d)
{
    return d == double(qint64(d)) ? QJsonValue(qint64(d)) : QJsonValue(d);
}

/// A media URL of a booru other than Gelbooru: without its query, and empty unless it is https
/// without a port on the site host or below it.
/// A post id other boorus may use in a post key: a positive integer in its plain form.
bool isPlainPositiveId(const QString &id)
{
    bool ok = false;
    const qint64 n = id.toLongLong(&ok);
    return ok && n > 0 && QString::number(n) == id;
}

QUrl ownMediaUrl(const QString &text, const core::BooruProfile &profile)
{
    if (text.isEmpty())
        return {};
    QUrl url(text);
    url.setQuery(QString());
    if (!url.isValid() || url.scheme() != QLatin1String("https") || url.port() != -1)
        return {};
    const QString host = url.host();
    const QString site = profile.siteHost;
    if (site.isEmpty() || (host != site && !host.endsWith(QLatin1Char('.') + site)))
        return {};
    return url;
}

} // namespace

std::optional<qint64> postedAtMs(const QString &value)
{
    if (value.isEmpty())
        return std::nullopt;
    static const QRegularExpression re(QStringLiteral(
        R"(^\s*(?:\w{3},?\s+)?(\w{3})\s+(\d{1,2})\s+(\d{1,2}):(\d{2}):(\d{2})\s+([+-]\d{4})\s+(\d{4})\s*$)"));
    const auto m = re.match(value);
    if (m.hasMatch()) {
        static const QStringList months{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        const int month = months.indexOf(m.captured(1).left(1).toUpper() + m.captured(1).mid(1).toLower()) + 1;
        if (month > 0) {
            const QDate date(m.captured(7).toInt(), month, m.captured(2).toInt());
            const QTime time(m.captured(3).toInt(), m.captured(4).toInt(), m.captured(5).toInt());
            const QString off = m.captured(6);
            const int offset = (off.mid(1, 2).toInt() * 3600 + off.mid(3, 2).toInt() * 60) *
                               (off.startsWith(QLatin1Char('-')) ? -1 : 1);
            if (date.isValid() && time.isValid()) {
                QDateTime dt(date, time, QTimeZone::UTC);
                return dt.toMSecsSinceEpoch() - qint64(offset) * 1000;
            }
        }
    }
    const QDateTime iso = QDateTime::fromString(value, Qt::ISODateWithMs);
    if (iso.isValid())
        return iso.toMSecsSinceEpoch();
    return std::nullopt;
}

std::optional<qint64> totalCount(const QJsonValue &json)
{
    if (!json.isObject())
        return std::nullopt;
    const QJsonValue attrs = json.toObject().value(QStringLiteral("@attributes"));
    if (!attrs.isObject())
        return std::nullopt;
    const auto n = num(attrs.toObject().value(QStringLiteral("count")));
    // The upper bound also keeps the cast defined; NaN fails both comparisons.
    if (!n || !(*n >= 0 && *n < 9.0e18) || *n != double(qint64(*n)))
        return std::nullopt;
    if (*n == 0)
        for (const QLatin1String list : {QLatin1String("post"), QLatin1String("favorite")})
            if (!records(json.toObject().value(list)).isEmpty())
                return std::nullopt;
    return qint64(*n);
}

QString tagCategory(const QString &type)
{
    if (type == QLatin1String("0"))
        return QStringLiteral("general");
    if (type == QLatin1String("1"))
        return QStringLiteral("artist");
    if (type == QLatin1String("3"))
        return QStringLiteral("copyright");
    if (type == QLatin1String("4"))
        return QStringLiteral("character");
    if (type == QLatin1String("5"))
        return QStringLiteral("metadata");
    return QStringLiteral("unknown");
}

bool isVideoUrl(const QUrl &url)
{
    static const QRegularExpression re(QStringLiteral(R"(\.(mp4|webm|mkv|mov|m4v|ogv)$)"),
                                       QRegularExpression::CaseInsensitiveOption);
    return url.isValid() && re.match(url.path()).hasMatch();
}

QList<Post> normalizePosts(const QJsonValue &json, const core::BooruProfile &profile)
{
    QList<Post> out;
    if (!json.isObject())
        return out;
    const bool gelbooru = profile.id == core::kGelbooru;
    const auto media = [&](const QString &text) {
        return gelbooru ? QUrl(text) : ownMediaUrl(text, profile);
    };
    for (const QJsonObject &p : records(json.toObject().value(QStringLiteral("post")))) {
        Post post;
        post.id = str(p.value(QStringLiteral("id")));
        if (!gelbooru && !isPlainPositiveId(post.id))
            continue; // it becomes part of the post key ("tbib.org:5")
        post.md5 = str(p.value(QStringLiteral("md5")));
        post.fileUrl = media(str(p.value(QStringLiteral("file_url"))));
        const QString preview = str(p.value(QStringLiteral("preview_url")));
        post.previewUrl = media(preview);
        if (post.previewUrl.isEmpty()) // none, or a foreign one: the file stands in
            post.previewUrl = post.fileUrl;
        const QString sample = str(p.value(QStringLiteral("sample_url")));
        if (const QUrl sampleUrl = media(sample); !sampleUrl.isEmpty() && sampleUrl != post.fileUrl)
            post.sampleUrl = sampleUrl;

        QJsonArray tags;
        for (const QString &t : str(p.value(QStringLiteral("tags")))
                                    .split(QRegularExpression(QStringLiteral("\\s+")),
                                           Qt::SkipEmptyParts))
            tags.append(decodeEntities(t));

        QJsonObject o;
        o.insert(QStringLiteral("id"), post.id);
        o.insert(QStringLiteral("tags"), tags);
        o.insert(QStringLiteral("width"), number(num(p.value(QStringLiteral("width"))).value_or(0)));
        o.insert(QStringLiteral("height"),
                 number(num(p.value(QStringLiteral("height"))).value_or(0)));
        const QString rating = str(p.value(QStringLiteral("rating")));
        o.insert(QStringLiteral("rating"), gelbooru ? rating : core::normalizeBooruRating(rating));
        if (const auto score = num(p.value(QStringLiteral("score"))))
            o.insert(QStringLiteral("score"), number(*score));
        if (const auto size = num(p.value(QStringLiteral("file_size"))); size && *size >= 0)
            o.insert(QStringLiteral("fileSize"), number(*size));
        if (const auto at = postedAtMs(str(p.value(QStringLiteral("created_at")))))
            o.insert(QStringLiteral("postedAt"), *at);
        o.insert(QStringLiteral("kind"),
                 isVideoUrl(post.fileUrl) ? QStringLiteral("video") : QStringLiteral("image"));
        o.insert(QStringLiteral("mediaType"), panbooru::core::mediaTypeForPath(post.fileUrl.path()));
        const QJsonValue hasNotes = p.value(QStringLiteral("has_notes"));
        if (hasNotes.isBool())
            o.insert(QStringLiteral("hasNotes"), hasNotes.toBool());
        else if (hasNotes.isString())
            o.insert(QStringLiteral("hasNotes"), hasNotes.toString() == QLatin1String("true"));
        if (str(p.value(QStringLiteral("status"))) == QLatin1String("deleted"))
            o.insert(QStringLiteral("deleted"), true);
        post.json = o;
        out.append(post);
    }
    return out;
}

QList<Tag> normalizeTags(const QJsonValue &json)
{
    QList<Tag> out;
    if (!json.isObject())
        return out;
    for (const QJsonObject &t : records(json.toObject().value(QStringLiteral("tag")))) {
        Tag tag;
        tag.name = decodeEntities(str(t.value(QStringLiteral("name"))));
        tag.category = tagCategory(str(t.value(QStringLiteral("type"))));
        tag.count = qint64(num(t.value(QStringLiteral("count"))).value_or(0));
        out.append(tag);
    }
    return out;
}

QList<Tag> postTagInfo(const QJsonValue &json)
{
    static const QSet<QString> named{QStringLiteral("artist"), QStringLiteral("copyright"),
                                     QStringLiteral("character"), QStringLiteral("metadata")};
    QList<Tag> out;
    QSet<QString> seen;
    for (const QJsonValue &post : json.toArray()) {
        for (const QJsonValue &v : post.toObject().value(QStringLiteral("tag_info")).toArray()) {
            const QJsonObject t = v.toObject();
            Tag tag;
            tag.name = decodeEntities(str(t.value(QStringLiteral("tag"))));
            if (tag.name.isEmpty() || seen.contains(tag.name))
                continue;
            const QString type = str(t.value(QStringLiteral("type")));
            tag.category = type == u"tag" || type == u"general" ? QStringLiteral("general")
                           : named.contains(type)               ? type
                                                                : tagCategory(type);
            tag.count = qint64(num(t.value(QStringLiteral("count"))).value_or(0));
            seen.insert(tag.name);
            out.append(tag);
        }
    }
    return out;
}

QString compileRatingTags(const QStringList &selected)
{
    static const QStringList order{"general", "sensitive", "questionable", "explicit"};
    QStringList chosen;
    for (const QString &r : order)
        if (selected.contains(r))
            chosen << r;
    if (chosen.isEmpty() || chosen.size() == order.size())
        return {};
    if (chosen.size() == 1)
        return QStringLiteral("rating:") + chosen.first();
    QStringList parts;
    for (auto it = order.crbegin(); it != order.crend(); ++it)
        if (!chosen.contains(*it))
            parts << QStringLiteral("-rating:") + *it;
    return parts.join(QLatin1Char(' '));
}

QString tagPrefix(const QString &pattern)
{
    if (pattern.isEmpty())
        return pattern;
    QString out;
    for (const QChar c : pattern) {
        if (c == QLatin1Char('\\') || c == QLatin1Char('%') || c == QLatin1Char('_'))
            out += QLatin1Char('\\');
        out += c;
    }
    return out + QLatin1Char('%');
}

} // namespace panbooru::backend::gelbooru
