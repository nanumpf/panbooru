#pragma once

#include <QHash>
#include <QMutex>
#include <QString>
#include <deque>

namespace panbooru::backend
{

/// The md5 of each remote post the source service handed out, by post key (core::PostKey). Saves
/// and lookups use it to recognize a file already saved from another booru. Thread-safe, bounded
/// like RatingRegistry (oldest entries are forgotten first).
class PostHashes
{
public:
    static constexpr int kCapacity = 50'000;

    /// Ignored for an empty key or an md5 that is not 32 hex digits; stored lower case.
    void remember(const QString &postKey, const QString &md5);
    /// "" when unknown.
    QString md5(const QString &postKey) const;

private:
    mutable QMutex m_mutex;
    QHash<QString, QString> m_md5;
    std::deque<QString> m_order;
};

} // namespace panbooru::backend
