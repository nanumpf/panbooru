#include "sidecars.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamWriter>

namespace panbooru::core
{

namespace
{
QStringList allTags(const DownloadedPost &post)
{
    QStringList out;
    for (const auto &category : post.tags)
        out += category.second;
    return out;
}

QJsonValue idValue(const QString &id)
{
    bool ok = false;
    const qint64 n = id.toLongLong(&ok);
    return ok ? QJsonValue(n) : QJsonValue(id);
}

void writeList(QXmlStreamWriter &xml, const QString &property, const QString &container,
               const QStringList &values)
{
    xml.writeStartElement(property);
    xml.writeStartElement(container);
    for (const QString &v : values)
        xml.writeTextElement(QStringLiteral("rdf:li"), v);
    xml.writeEndElement();
    xml.writeEndElement();
}
} // namespace

QString postPageUrl(const QString &id)
{
    return QStringLiteral("https://gelbooru.com/index.php?page=post&s=view&id=%1").arg(id);
}

QByteArray sidecarJson(const DownloadedPost &post)
{
    const qsizetype dot = post.file.lastIndexOf(u'.');
    QJsonObject o{{"category", post.source},
                  {"id", idValue(post.id)},
                  {"md5", post.md5},
                  {"width", post.width},
                  {"height", post.height},
                  {"rating", post.rating},
                  {"score", post.score},
                  {"tags", allTags(post).join(u' ')},
                  {"filename", dot > 0 ? post.file.left(dot) : post.file},
                  {"extension", dot > 0 ? post.file.mid(dot + 1) : QString()}};
    QJsonObject byCategory;
    for (const auto &category : post.tags) {
        o.insert(QStringLiteral("tags_") + category.first, category.second.join(u' '));
        byCategory.insert(category.first, QJsonArray::fromStringList(category.second));
    }
    o.insert(QStringLiteral("panbooru"), QJsonObject{{"format", "panbooru-sidecar-1"},
                                                     {"sha256", post.sha256},
                                                     {"size", post.size},
                                                     {"mime", post.mime},
                                                     {"page", postPageUrl(post.id)},
                                                     {"tags", byCategory}});
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

QByteArray sidecarXmp(const DownloadedPost &post)
{
    QStringList paths;
    QStringList hierarchy;
    for (const auto &category : post.tags)
        for (const QString &tag : category.second) {
            paths << category.first + u'/' + tag;
            hierarchy << category.first + u'|' + tag;
        }
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement(QStringLiteral("x:xmpmeta"));
    xml.writeAttribute(QStringLiteral("xmlns:x"), QStringLiteral("adobe:ns:meta/"));
    xml.writeStartElement(QStringLiteral("rdf:RDF"));
    xml.writeAttribute(QStringLiteral("xmlns:rdf"),
                       QStringLiteral("http://www.w3.org/1999/02/22-rdf-syntax-ns#"));
    xml.writeStartElement(QStringLiteral("rdf:Description"));
    xml.writeAttribute(QStringLiteral("rdf:about"), QString());
    xml.writeAttribute(QStringLiteral("xmlns:dc"), QStringLiteral("http://purl.org/dc/elements/1.1/"));
    xml.writeAttribute(QStringLiteral("xmlns:digiKam"), QStringLiteral("http://www.digikam.org/ns/1.0/"));
    xml.writeAttribute(QStringLiteral("xmlns:lr"), QStringLiteral("http://ns.adobe.com/lightroom/1.0/"));
    xml.writeAttribute(QStringLiteral("xmlns:xmp"), QStringLiteral("http://ns.adobe.com/xap/1.0/"));
    writeList(xml, QStringLiteral("dc:subject"), QStringLiteral("rdf:Bag"), allTags(post));
    writeList(xml, QStringLiteral("digiKam:TagsList"), QStringLiteral("rdf:Seq"), paths);
    writeList(xml, QStringLiteral("lr:hierarchicalSubject"), QStringLiteral("rdf:Bag"), hierarchy);
    QStringList identifiers;
    if (!post.md5.isEmpty())
        identifiers << QStringLiteral("md5:") + post.md5;
    if (!post.id.isEmpty())
        identifiers << post.source + u':' + post.id;
    if (!identifiers.isEmpty())
        writeList(xml, QStringLiteral("xmp:Identifier"), QStringLiteral("rdf:Bag"), identifiers);
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEndDocument();
    return out;
}

QByteArray sidecarText(const DownloadedPost &post)
{
    QStringList lines;
    for (const auto &category : post.tags) {
        QString ns;
        if (category.first == QLatin1String("artist"))
            ns = QStringLiteral("creator:");
        else if (category.first == QLatin1String("copyright"))
            ns = QStringLiteral("series:");
        else if (category.first != QLatin1String("general"))
            ns = category.first + u':';
        for (const QString &tag : category.second)
            lines << ns + tag;
    }
    if (!post.rating.isEmpty())
        lines << QStringLiteral("rating:") + post.rating;
    return (lines.join(u'\n') + u'\n').toUtf8();
}

QStringList sidecarKinds()
{
    return {QStringLiteral("json"), QStringLiteral("xmp"), QStringLiteral("txt")};
}

QByteArray sidecarFor(const QString &kind, const DownloadedPost &post)
{
    if (kind == QLatin1String("json"))
        return sidecarJson(post);
    if (kind == QLatin1String("xmp"))
        return sidecarXmp(post);
    if (kind == QLatin1String("txt"))
        return sidecarText(post);
    return {};
}

} // namespace panbooru::core
