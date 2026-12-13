#include "gelboorunormalize.h"

#include "core/playable.h"

#include <QDateTime>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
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
    if (n && *n == double(qint64(*n)) && *n > 0)
        return qint64(*n);
    return std::nullopt;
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

QString decodeEntities(const QString &text)
{
    if (!text.contains(QLatin1Char('&')))
        return text;
    static const QRegularExpression entity(QStringLiteral("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|amp|quot|apos|lt|gt);"));
    QString out;
    qsizetype at = 0;
    auto it = entity.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(text).mid(at, m.capturedStart() - at);
        const QString e = m.captured(1);
        char32_t code = 0;
        if (e == QLatin1String("amp")) code = '&';
        else if (e == QLatin1String("quot")) code = '"';
        else if (e == QLatin1String("apos")) code = '\'';
        else if (e == QLatin1String("lt")) code = '<';
        else if (e == QLatin1String("gt")) code = '>';
        else if (e.startsWith(QLatin1String("#x")) || e.startsWith(QLatin1String("#X")))
            code = char32_t(e.mid(2).toUInt(nullptr, 16));
        else
            code = char32_t(e.mid(1).toUInt());
        if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
            out += m.captured(0);
        else
            out += QString::fromUcs4(&code, 1);
        at = m.capturedEnd();
    }
    out += QStringView(text).mid(at);
    return out;
}

QList<Post> normalizePosts(const QJsonValue &json)
{
    QList<Post> out;
    if (!json.isObject())
        return out;
    for (const QJsonObject &p : records(json.toObject().value(QStringLiteral("post")))) {
        Post post;
        post.id = str(p.value(QStringLiteral("id")));
        post.fileUrl = QUrl(str(p.value(QStringLiteral("file_url"))));
        const QString preview = str(p.value(QStringLiteral("preview_url")));
        post.previewUrl = preview.isEmpty() ? post.fileUrl : QUrl(preview);
        const QString sample = str(p.value(QStringLiteral("sample_url")));
        if (!sample.isEmpty() && QUrl(sample) != post.fileUrl)
            post.sampleUrl = QUrl(sample);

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
        o.insert(QStringLiteral("rating"), str(p.value(QStringLiteral("rating"))));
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
