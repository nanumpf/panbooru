#include "viewerlogic.h"

#include "core/viewernav.h"

using namespace panbooru::core;

QStringList ViewerLogic::idsOf(const QVariantList &posts)
{
    QStringList ids;
    ids.reserve(posts.size());
    for (const QVariant &p : posts)
        ids.append(p.toMap().value(QStringLiteral("id")).toString());
    return ids;
}

int ViewerLogic::indexOfId(const QVariantList &posts, const QString &id) const
{
    return int(idsOf(posts).indexOf(id));
}

int ViewerLogic::step(const QVariantList &posts, const QString &currentId, int delta) const
{
    return viewerStep(idsOf(posts), currentId, delta);
}

bool ViewerLogic::isBlurred(const QVariantMap &post, const QVariantMap &revealed) const
{
    return post.value(QStringLiteral("blacklisted")).toBool() &&
           !revealed.value(post.value(QStringLiteral("id")).toString()).toBool();
}

int ViewerLogic::stepUnblurred(const QVariantList &posts, const QString &currentId, int delta,
                               const QVariantMap &revealed) const
{
    QSet<QString> skipped;
    for (const QVariant &p : posts) {
        const QVariantMap post = p.toMap();
        if (isBlurred(post, revealed))
            skipped.insert(post.value(QStringLiteral("id")).toString());
    }
    return viewerStepSkipping(idsOf(posts), skipped, currentId, delta);
}

bool ViewerLogic::wantsMore(int index, int count) const
{
    return viewerWantsMore(index, count);
}

QVariantMap ViewerLogic::afterRemoval(const QVariantList &posts, const QString &removedId) const
{
    const ViewerAfterRemoval r = viewerAfterRemoval(idsOf(posts), removedId);
    return {{QStringLiteral("nextId"), r.nextId}, {QStringLiteral("direction"), r.direction}};
}

QString ViewerLogic::downloadName(const QVariantMap &post) const
{
    return viewerDownloadName(post.value(QStringLiteral("remoteId")).toString(),
                              post.value(QStringLiteral("id")).toString(),
                              post.value(QStringLiteral("mediaType")).toString());
}

QString ViewerLogic::externalUrl(const QVariantMap &post) const
{
    return viewerExternalUrl(post.value(QStringLiteral("remoteId")).toString(),
                             post.value(QStringLiteral("id")).toString());
}
