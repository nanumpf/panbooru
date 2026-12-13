#include "gelboorunotes.h"

#include <QJsonObject>
#include <QXmlStreamReader>

namespace panbooru::backend::gelbooru
{

std::optional<QList<Note>> parseNotesXml(const QByteArray &xml)
{
    QXmlStreamReader reader(xml);
    if (!reader.readNextStartElement() || reader.name() != QLatin1String("notes"))
        return std::nullopt;
    QList<Note> notes;
    while (reader.readNextStartElement()) {
        if (reader.name() != QLatin1String("note")) {
            reader.skipCurrentElement();
            continue;
        }
        const QXmlStreamAttributes a = reader.attributes();
        Note n;
        n.id = a.value(QLatin1String("id")).toString();
        n.x = a.value(QLatin1String("x")).toDouble();
        n.y = a.value(QLatin1String("y")).toDouble();
        n.width = a.value(QLatin1String("width")).toDouble();
        n.height = a.value(QLatin1String("height")).toDouble();
        n.body = a.value(QLatin1String("body")).toString();
        const bool active = a.value(QLatin1String("is_active")) != QLatin1String("false");
        if (active && n.width > 0 && n.height > 0)
            notes.append(n);
        reader.skipCurrentElement();
    }
    if (reader.hasError())
        return std::nullopt;
    return notes;
}

QJsonArray notesToJson(const QList<Note> &notes)
{
    QJsonArray out;
    for (const Note &n : notes)
        out.append(QJsonObject{{QStringLiteral("id"), n.id},
                               {QStringLiteral("x"), n.x},
                               {QStringLiteral("y"), n.y},
                               {QStringLiteral("width"), n.width},
                               {QStringLiteral("height"), n.height},
                               {QStringLiteral("body"), n.body}});
    return out;
}

} // namespace panbooru::backend::gelbooru
