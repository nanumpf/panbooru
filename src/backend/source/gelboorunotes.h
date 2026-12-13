#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QList>
#include <QString>
#include <optional>

namespace panbooru::backend::gelbooru
{

/// One Gelbooru note: a box in original-image pixels and its text. `body` is the decoded
/// attribute, inline markup (`<i>`, `<b>`, `<br>`, `<tn>`) kept as is.
struct Note {
    QString id;
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
    QString body;
};

/// The notes endpoint's answer (`<notes type="array"><note .../></notes>`, XML even with
/// `json=1`). Leaves out inactive notes and notes without area. nullopt when the root is not
/// `<notes>` or the XML is malformed.
std::optional<QList<Note>> parseNotesXml(const QByteArray &xml);

/// `[{id, x, y, width, height, body}]`, the shape stored in `post_notes` and handed to QML.
QJsonArray notesToJson(const QList<Note> &notes);

} // namespace panbooru::backend::gelbooru
