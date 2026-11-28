#pragma once

#include <QList>
#include <QString>

namespace panbooru::core
{

/// Gap between justified tiles. Mirrors `thumbnailGap` in the web client's `justify.ts`.
inline constexpr double thumbnailGap = 4;

struct JustifiedItem {
    QString id;
    double width = 0;
    double height = 0;
};

using JustifiedRow = QList<JustifiedItem>;

/// Port of `justifyRows` from `panbooru/src/lib/justify.ts`.
/// Rows that reach `containerWidth` are scaled to fill it exactly; the last row keeps
/// `targetHeight` and stays short. Behavior must match the TypeScript original exactly.
QList<JustifiedRow> justifyRows(const QList<JustifiedItem> &items, double containerWidth,
                                double targetHeight);

} // namespace panbooru::core
