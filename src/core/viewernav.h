#pragma once

#include <QSet>
#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// Viewer navigation decisions, on the ordered post ids of the list the viewer walks through.

/// Index of the post `delta` steps from `currentId`, or -1 at either end or when `currentId` is
/// not in `ids`.
int viewerStep(const QStringList &ids, const QString &currentId, int delta);

/// `viewerStep` that steps over the posts in `skipped` (tag blacklist, docs/features/
/// tag-blacklist.md: posts drawn blurred and not revealed), so next/previous never land on one.
/// Moves |delta| posts that are not skipped in the direction of `delta`. The current post may be
/// skipped itself (a blurred post opened explicitly). -1 when there is no such post, when `delta`
/// is 0, or when `currentId` is not in `ids`.
int viewerStepSkipping(const QStringList &ids, const QSet<QString> &skipped,
                       const QString &currentId, int delta);

/// True when the viewer is close enough to the end of what is loaded to ask for more
/// (within the last `margin` posts of a non-empty list).
bool viewerWantsMore(int index, int count, int margin = 6);

/// What the viewer shows after removing `removedId`: the next post, else the previous one
/// (`nextId` empty when the list held only that post). `direction` is the slide direction
/// (1 forward, -1 back).
struct ViewerAfterRemoval {
    QString nextId;
    int direction = 1;
};
ViewerAfterRemoval viewerAfterRemoval(const QStringList &ids, const QString &removedId);

/// File name for downloading a post's original: its booru's own id (else the library id) plus the
/// extension for `mediaType` (none for unknown types). `remoteId` is a post key.
QString viewerDownloadName(const QString &remoteId, const QString &id, const QString &mediaType);

/// The post's page on its booru (`remoteId` is a post key; else the library id is taken as a
/// Gelbooru id).
QString viewerExternalUrl(const QString &remoteId, const QString &id);

} // namespace panbooru::core
