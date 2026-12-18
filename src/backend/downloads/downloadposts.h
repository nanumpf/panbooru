#pragma once

#include "backend/source/gelboorunormalize.h"
#include "core/booruprofile.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace panbooru::backend::downloads
{

/// A post as a search download needs it (`id` is the booru's own). `fileUrl` stays in the
/// backend.
struct DownloadPost {
    qint64 id = 0;
    QString md5;
    QString ext;
    QString rating;
    double score = 0;
    double width = 0;
    double height = 0;
    QStringList tags;
    QUrl fileUrl;
};

/// The usable posts of normalized posts: those with a numeric id, an md5 and a file URL.
QList<DownloadPost> downloadPosts(const QList<gelbooru::Post> &posts);
/// The usable posts of a dapi `s=post` reply of `profile`'s booru (`gelbooru::normalizePosts`).
QList<DownloadPost> downloadPosts(const QJsonValue &json,
                                  const core::BooruProfile &profile = core::gelbooruProfile());
/// Ids of every post in the reply, usable or not (for the walk's cursor and its end).
QList<qint64> replyPostIds(const QJsonValue &json);

} // namespace panbooru::backend::downloads
