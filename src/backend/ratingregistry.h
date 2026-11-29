#pragma once

#include <QHash>
#include <QMutex>
#include <QString>
#include <deque>

namespace panbooru::backend
{

/// Ratings of the remote posts the source service handed out, by post id and by media ref
/// (docs/SAFE-MODE-PLAN.md). Remote refs are opaque URLs, so this is how the media service and the
/// saved-search covers learn whether a remote post is General. Thread-safe, bounded (oldest
/// entries are forgotten first); a forgotten or never-seen post counts as unsafe.
class RatingRegistry
{
public:
    static constexpr int kCapacity = 50'000;

    void rememberPost(const QString &postId, const QString &rating);
    void rememberRef(const QString &mediaRef, const QString &rating);
    /// True only for a remembered General post / ref.
    bool isSafePost(const QString &postId) const;
    bool isSafeRef(const QString &mediaRef) const;

private:
    void remember(const QString &key, bool safe);
    bool isSafe(const QString &key) const;

    mutable QMutex m_mutex;
    QHash<QString, bool> m_safe;
    std::deque<QString> m_order;
};

} // namespace panbooru::backend
