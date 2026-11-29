#include "core/justify.h"

#include <algorithm>

namespace panbooru::core
{

QList<JustifiedRow> justifyRows(const QList<JustifiedItem> &items, double containerWidth,
                                double targetHeight)
{
    QList<JustifiedRow> rows;
    JustifiedRow row;
    double ratio = 0;

    for (const JustifiedItem &item : items) {
        row.append(item);
        ratio += item.width / std::max(item.height, 1.0);
        const double width = ratio * targetHeight + thumbnailGap * (row.size() - 1);
        if (width >= containerWidth && row.size() > 1) {
            const double scale = (containerWidth - thumbnailGap * (row.size() - 1)) / ratio;
            JustifiedRow scaled;
            scaled.reserve(row.size());
            for (const JustifiedItem &entry : std::as_const(row)) {
                scaled.append(
                    {entry.id, (entry.width / std::max(entry.height, 1.0)) * scale, scale});
            }
            rows.append(scaled);
            row.clear();
            ratio = 0;
        }
    }

    if (!row.isEmpty()) {
        JustifiedRow last;
        last.reserve(row.size());
        for (const JustifiedItem &entry : std::as_const(row)) {
            last.push_back({entry.id, (entry.width / std::max(entry.height, 1.0)) * targetHeight,
                         targetHeight});
        }
        rows.append(last);
    }
    return rows;
}

} // namespace panbooru::core
