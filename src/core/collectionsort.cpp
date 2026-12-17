#include "core/collectionsort.h"

#include <cmath>

#include "core/numberformat.h"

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

QString collectionOrder(const QString &sort, const QString &timeColumn, double seed)
{
    const bool integer = std::isfinite(seed) && std::floor(seed) == seed;
    const QString salt = integer ? jsNumberString(seed) : QStringLiteral("0");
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
        return QStringLiteral("((length(saved_items.id) * 17 + unicode(substr(saved_items.id, 1, "
                              "1)) + %1) % 9973), saved_items.id")
            .arg(salt);
    return timeColumn + QStringLiteral(" desc, saved_items.id desc");
}

} // namespace panbooru::core
