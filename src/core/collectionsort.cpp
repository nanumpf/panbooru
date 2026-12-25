#include "core/collectionsort.h"

namespace panbooru::core
{

const QStringList &collectionSorts()
{
    static const QStringList sorts{"Date added", "Newest", "Oldest", "Highest score", "Random"};
    return sorts;
}

QString collectionSort(const QString &value, const QString &fallback)
{
    return collectionSorts().contains(value) ? value : fallback;
}

QString collectionOrder(const QString &sort, const QString &timeColumn)
{
    if (sort == QLatin1String("Newest"))
        return QStringLiteral("saved_items.posted_at desc, cast(saved_items.remote_id as integer) "
                              "desc, saved_items.id desc");
    if (sort == QLatin1String("Oldest"))
        return QStringLiteral("saved_items.posted_at asc, cast(saved_items.remote_id as integer) "
                              "asc, saved_items.id asc");
    if (sort == QLatin1String("Highest score"))
        return QStringLiteral("coalesce(cast(json_extract(post_snapshots.snapshot, '$.score') as "
                              "integer), -1) desc, saved_items.id desc");
    if (sort == QLatin1String("Random"))
        return QStringLiteral("saved_items.id");
    return timeColumn + QStringLiteral(" desc, saved_items.id desc");
}

quint64 randomOrderKey(const QString &id, qint64 seed)
{
    // The finalizer of SplitMix64: every input bit reaches every output bit.
    const auto mix = [](quint64 z) {
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    };
    // FNV-1a over the id's UTF-8 bytes, started from the mixed seed.
    quint64 hash = mix(quint64(seed) + 0x9e3779b97f4a7c15ULL);
    const QByteArray bytes = id.toUtf8();
    for (const char byte : bytes)
        hash = (hash ^ quint8(byte)) * 0x100000001b3ULL;
    return mix(hash);
}

} // namespace panbooru::core
