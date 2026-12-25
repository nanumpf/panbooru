#pragma once

#include "core/booruprofile.h"
#include "core/htmlentities.h"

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
                      ///< hasNotes? (from `has_notes`), deleted? (true, from `status`)
    QUrl fileUrl;
    QUrl previewUrl;
    QUrl sampleUrl; ///< Empty when the post has no distinct sample.
    QString md5;    ///< From `md5`, as the booru gives it; empty when missing.
};

struct Tag {
    QString name;
    QString category;
    qint64 count = 0;
};

/// `created_at` such as "Sat Dec 14 04:00:44 -0600 2024" (or ISO 8601) to Unix ms.
std::optional<qint64> postedAtMs(const QString &value);

/// Decodes the HTML entities Gelbooru leaves in tag names (see core/htmlentities.h).
using core::decodeEntities;
/// `@attributes.count` when it is a whole number, 0 included. nullopt when the total is unknown: no
/// count, an invalid one, or a count of 0 in a reply that has posts (or favorites).
std::optional<qint64> totalCount(const QJsonValue &json);
/// Gelbooru tag `type` code to category name ("unknown" for anything else).
QString tagCategory(const QString &type);
/// The tags of every post in a reply asked with `fields=tag_info` (a JSON array of posts, each
/// with `tag_info: [{tag, count, type}]`, `type` spelled out: "tag" is general), each name once.
QList<Tag> postTagInfo(const QJsonValue &json);
/// Lenient: `post` may be an array, a single object or missing. For a booru other than Gelbooru
/// the ratings are spelled out (`normalizeBooruRating`), queries are stripped from media URLs, and
/// a media URL whose host is neither the profile's site host nor a subdomain of it is cleared, so
/// one booru's reply never points at another's hosts.
QList<Post> normalizePosts(const QJsonValue &json,
                           const core::BooruProfile &profile = core::gelbooruProfile());
QList<Tag> normalizeTags(const QJsonValue &json);
bool isVideoUrl(const QUrl &url);
/// Rating selection to search tags: "" for none/all, `rating:x` for one, else negations.
QString compileRatingTags(const QStringList &selected);
/// `name_pattern` is SQL LIKE: escape `\`, `%` and `_`, then append `%`.
QString tagPrefix(const QString &pattern);

} // namespace panbooru::backend::gelbooru
