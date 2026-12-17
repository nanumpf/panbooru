#include "posthashes.h"

#include <QRegularExpression>

namespace panbooru::backend
{

void PostHashes::remember(const QString &postKey, const QString &md5)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{32}$"));
    if (postKey.isEmpty() || !hex.match(md5).hasMatch())
        return;
    QMutexLocker lock(&m_mutex);
    auto it = m_md5.find(postKey);
    if (it != m_md5.end()) {
        *it = md5.toLower();
        return;
    }
    m_md5.insert(postKey, md5.toLower());
    m_order.push_back(postKey);
    while (int(m_order.size()) > kCapacity) {
        m_md5.remove(m_order.front());
        m_order.pop_front();
    }
}

QString PostHashes::md5(const QString &postKey) const
{
    QMutexLocker lock(&m_mutex);
    return m_md5.value(postKey);
}

} // namespace panbooru::backend
