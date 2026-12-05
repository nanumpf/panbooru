#include "core/viewernav.h"

#include <QHash>
#include <QUrl>

namespace panbooru::core
{

int viewerStep(const QStringList &ids, const QString &currentId, int delta)
{
    const qsizetype at = ids.indexOf(currentId);
    if (at < 0)
        return -1;
    const qsizetype next = at + delta;
    return next >= 0 && next < ids.size() ? int(next) : -1;
}

int viewerStepSkipping(const QStringList &ids, const QSet<QString> &skipped,
                       const QString &currentId, int delta)
{
    const qsizetype at = ids.indexOf(currentId);
    if (at < 0 || delta == 0)
        return -1;
    const int direction = delta > 0 ? 1 : -1;
    int remaining = delta > 0 ? delta : -delta;
    for (qsizetype i = at + direction; i >= 0 && i < ids.size(); i += direction) {
        if (skipped.contains(ids.at(i)))
            continue;
        if (--remaining == 0)
            return int(i);
    }
    return -1;
}

bool viewerWantsMore(int index, int count, int margin)
{
    return count > 0 && index >= count - margin;
}

ViewerAfterRemoval viewerAfterRemoval(const QStringList &ids, const QString &removedId)
{
    ViewerAfterRemoval out;
    const qsizetype at = ids.indexOf(removedId);
    if (at < 0)
        return out;
    if (at + 1 < ids.size()) {
        out.nextId = ids.at(at + 1);
        out.direction = 1;
    } else if (at > 0) {
        out.nextId = ids.at(at - 1);
        out.direction = -1;
    }
    return out;
}

QString viewerDownloadName(const QString &remoteId, const QString &id, const QString &mediaType)
{
    static const QHash<QString, QString> extensions{
        {QStringLiteral("image/jpeg"), QStringLiteral(".jpg")},
        {QStringLiteral("image/png"), QStringLiteral(".png")},
        {QStringLiteral("image/gif"), QStringLiteral(".gif")},
        {QStringLiteral("image/webp"), QStringLiteral(".webp")},
        {QStringLiteral("video/mp4"), QStringLiteral(".mp4")},
        {QStringLiteral("video/webm"), QStringLiteral(".webm")},
    };
    return (remoteId.isEmpty() ? id : remoteId) + extensions.value(mediaType);
}

QString viewerExternalUrl(const QString &remoteId, const QString &id)
{
    return QStringLiteral("https://gelbooru.com/index.php?page=post&s=view&id=") +
           QString::fromLatin1(QUrl::toPercentEncoding(remoteId.isEmpty() ? id : remoteId));
}

} // namespace panbooru::core
