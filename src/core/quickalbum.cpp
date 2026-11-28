#include "core/quickalbum.h"

#include <QJsonObject>

namespace panbooru::core
{

QHash<QString, QuickAlbum> readQuickTargets(const QJsonValue &parsed)
{
    QHash<QString, QuickAlbum> clean;
    if (!parsed.isObject())
        return clean;
    const QJsonObject object = parsed.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QJsonObject album = it.value().toObject();
        if (it.value().isObject() && album.value("id").isString() && album.value("name").isString())
            clean.insert(it.key(), {album.value("id").toString(), album.value("name").toString()});
    }
    return clean;
}

QJsonValue quickTargetsToJson(const QHash<QString, QuickAlbum> &targets)
{
    QJsonObject object;
    for (auto it = targets.begin(); it != targets.end(); ++it)
        object.insert(it.key(), QJsonObject{{"id", it->id}, {"name", it->name}});
    return object;
}

std::optional<QuickAlbum> QuickAlbumState::target(const QString &viewId) const
{
    const auto found = m_targets.constFind(viewId);
    if (found == m_targets.constEnd())
        return std::nullopt;
    return *found;
}

void QuickAlbumState::setTarget(const QString &viewId, const std::optional<QuickAlbum> &album)
{
    if (album)
        m_targets.insert(viewId, *album);
    else
        m_targets.remove(viewId);
}

bool QuickAlbumState::hasUndo(qint64 nowMs) const
{
    return m_pending && nowMs - m_pending->at < kQuickUndoMs;
}

void QuickAlbumState::afterRemove(const QString &albumId)
{
    if (m_pending && m_pending->albumId == albumId)
        m_pending.reset();
}

void QuickAlbumState::afterAdd(const QString &albumId, const std::optional<QString> &itemId,
                               qint64 nowMs)
{
    if (itemId)
        m_pending = Pending{albumId, *itemId, nowMs};
    else
        m_pending.reset();
}

std::optional<QuickAlbumState::Pending> QuickAlbumState::takeUndo(qint64 nowMs)
{
    const auto last = m_pending;
    m_pending.reset();
    if (!last || !(nowMs - last->at < kQuickUndoMs))
        return std::nullopt;
    return last;
}

} // namespace panbooru::core
