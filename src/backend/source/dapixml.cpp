#include "dapixml.h"

#include <QJsonArray>
#include <QSet>
#include <QXmlStreamReader>

namespace panbooru::backend
{

namespace
{

/// Attributes that Gelbooru's JSON carries as numbers.
bool isNumberAttribute(QStringView element, QStringView name)
{
    static const QSet<QString> post{
        QStringLiteral("id"),
        QStringLiteral("score"),
        QStringLiteral("width"),
        QStringLiteral("height"),
        QStringLiteral("change"),
        QStringLiteral("creator_id"),
        QStringLiteral("parent_id"),
        QStringLiteral("sample"),
        QStringLiteral("sample_width"),
        QStringLiteral("sample_height"),
        QStringLiteral("preview_width"),
        QStringLiteral("preview_height"),
        QStringLiteral("file_size"),
        QStringLiteral("post_locked"),
    };
    static const QSet<QString> tag{QStringLiteral("id"), QStringLiteral("count"),
                                   QStringLiteral("type")};
    static const QSet<QString> list{QStringLiteral("count"), QStringLiteral("offset"),
                                    QStringLiteral("limit")};
    if (element == u"post")
        return post.contains(name.toString());
    if (element == u"tag")
        return tag.contains(name.toString());
    return list.contains(name.toString());
}

/// The attributes of the current element as Gelbooru's JSON would have them.
QJsonObject attributesOf(const QXmlStreamReader &xml)
{
    QJsonObject out;
    const QStringView element = xml.name();
    for (const QXmlStreamAttribute &a : xml.attributes()) {
        const QString name = a.name().toString();
        const QString value = a.value().toString();
        if (!isNumberAttribute(element, name)) {
            out.insert(name, value);
            continue;
        }
        const QString trimmed = value.trimmed();
        if (trimmed.isEmpty())
            continue; // `score=""`: absent, never 0
        bool ok = false;
        const qint64 n = trimmed.toLongLong(&ok);
        if (ok) {
            out.insert(name, n);
            continue;
        }
        const double d = trimmed.toDouble(&ok);
        out.insert(name, ok ? QJsonValue(d) : QJsonValue(value));
    }
    return out;
}

} // namespace

bool mentionsAuthentication(const QString &text)
{
    return text.contains(QLatin1String("authenticat"), Qt::CaseInsensitive);
}

std::optional<QJsonObject> dapiXmlToJson(const QByteArray &body, bool *authError)
{
    if (authError)
        *authError = false;
    QXmlStreamReader xml(body);
    if (!xml.readNextStartElement())
        return std::nullopt;
    const QString root = xml.name().toString();

    if (root == u"error") {
        const QString text = xml.readElementText(QXmlStreamReader::SkipChildElements);
        if (!xml.hasError() && authError)
            *authError = mentionsAuthentication(text);
        return std::nullopt;
    }

    QJsonObject out;
    QString child;
    if (root == u"posts") {
        child = QStringLiteral("post");
        out.insert(QStringLiteral("@attributes"), attributesOf(xml));
    } else if (root == u"tags" || root == u"tag") {
        // An empty tag list comes as `<tag type="array"/>` on some boorus.
        child = QStringLiteral("tag");
    } else {
        return std::nullopt;
    }

    QJsonArray items;
    if (root != u"tag") {
        while (xml.readNextStartElement()) {
            if (xml.name() == child)
                items.append(attributesOf(xml));
            xml.skipCurrentElement();
        }
    } else {
        xml.skipCurrentElement();
    }
    // Anything after the root, or a parse error inside it, makes the reply unusable.
    while (!xml.atEnd() && !xml.hasError())
        xml.readNext();
    if (xml.hasError())
        return std::nullopt;
    out.insert(child, items);
    return out;
}

} // namespace panbooru::backend
