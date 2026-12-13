#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QUrl>
#include <optional>

namespace panbooru::backend::gelbooru
{

/// A post as the API returns it, normalized to the legacy QML shape (without `mediaRef`, which
/// needs the saved-item lookup) plus the upstream URLs. The URLs stay in the backend.
struct Post {
    QString id;
    QJsonObject json; ///< id, tags, width, height, rating, score?, fileSize?, postedAt?, kind, mediaType,
                      ///< hasNotes? (from `has_notes`)
    QUrl fileUrl;
    QUrl previewUrl;
    QUrl sampleUrl; ///< Empty when the post has no distinct sample.
};

struct Tag {
    QString name;
    QString category;
    qint64 count = 0;
};

/// `created_at` such as "Sat Dec 14 04:00:44 -0600 2024" (or ISO 8601) to Unix ms.
std::optional<qint64> postedAtMs(const QString &value);

/// Gelbooru HTML-escapes tag names in a post's `tags` field (`girls&#039;_frontline`), while its
/// tag API answers with the plain name. Decodes `&#NN;`, `&#xHH;`, `&amp;`, `&quot;`, `&apos;`,
/// `&lt;` and `&gt;`; anything else is left as it is.
QString decodeEntities(const QString &text);
/// `@attributes.count` when it is a positive integer.
std::optional<qint64> totalCount(const QJsonValue &json);
/// Gelbooru tag `type` code to category name ("unknown" for anything else).
QString tagCategory(const QString &type);
/// Lenient: `post` may be an array, a single object or missing.
QList<Post> normalizePosts(const QJsonValue &json);
QList<Tag> normalizeTags(const QJsonValue &json);
bool isVideoUrl(const QUrl &url);
/// Rating selection to search tags: "" for none/all, `rating:x` for one, else negations.
QString compileRatingTags(const QStringList &selected);
/// `name_pattern` is SQL LIKE: escape `\`, `%` and `_`, then append `%`.
QString tagPrefix(const QString &pattern);

} // namespace panbooru::backend::gelbooru
