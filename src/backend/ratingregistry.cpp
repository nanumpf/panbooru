#include "ratingregistry.h"

#include "core/safemode.h"

namespace panbooru::backend
{

void RatingRegistry::rememberPost(const QString &postId, const QString &rating)
{
    if (!postId.isEmpty())
        remember(QStringLiteral("p:") + postId, core::isSafeRating(rating));
}

void RatingRegistry::rememberRef(const QString &mediaRef, const QString &rating)
{
    if (!mediaRef.isEmpty())
        remember(QStringLiteral("m:") + mediaRef, core::isSafeRating(rating));
}

bool RatingRegistry::isSafePost(const QString &postId) const
{
    return isSafe(QStringLiteral("p:") + postId);
}

bool RatingRegistry::isSafeRef(const QString &mediaRef) const
{
    return isSafe(QStringLiteral("m:") + mediaRef);
}

void RatingRegistry::remember(const QString &key, bool safe)
{
    QMutexLocker lock(&m_mutex);
    auto it = m_safe.find(key);
    if (it != m_safe.end()) {
        // A post's rating can change upstream; the newest answer wins.
        *it = safe;
        return;
    }
    m_safe.insert(key, safe);
    m_order.push_back(key);
    while (int(m_order.size()) > kCapacity) {
        m_safe.remove(m_order.front());
        m_order.pop_front();
    }
}

bool RatingRegistry::isSafe(const QString &key) const
{
    QMutexLocker lock(&m_mutex);
    return m_safe.value(key, false);
}

} // namespace panbooru::backend
