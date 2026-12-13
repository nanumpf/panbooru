#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace panbooru::backend::downloads
{

/// A Gelbooru post as a search download needs it. `fileUrl` stays in the backend.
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

/// The usable posts of a dapi `s=post` reply: `gelbooru::normalizePosts` plus each raw post's
/// `md5`. Posts without an id, md5 or file URL are left out.
QList<DownloadPost> downloadPosts(const QJsonValue &json);
/// Ids of every post in the reply, usable or not (for the walk's cursor and its end).
QList<qint64> replyPostIds(const QJsonValue &json);

} // namespace panbooru::backend::downloads
