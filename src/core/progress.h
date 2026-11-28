#pragma once

#include <QJsonObject>
#include <QString>
#include <optional>

#include "core/navigation.h"

namespace panbooru::core
{

/// Port of `progress.ts`. "Position" is the 1-based index of the viewer's post in `posts`.
struct Progress {
    qint64 furthest = 0;
    /// Gelbooru's match count, or the loaded count when it reported none.
    qint64 total = 0;
    /// Whether `total` is a real count rather than what has loaded so far.
    bool known = false;
    int percent = 0;
};

struct ProgressText {
    QString count;
    QString total; ///< empty when the total is unknown
    bool hasTotal = false;
    QString title;
};

/// 1-based position of the post open in the viewer; 0 in the gallery or when unknown.
qint64 positionOf(const ExplorationView &view);
qint64 advancedFurthest(const ExplorationView &view);
/// The post at the furthest position when it is loaded.
std::optional<QJsonObject> furthestPost(const ExplorationView &view);
std::optional<Progress> progressOf(const ExplorationView &view);
ProgressText progressText(const Progress &progress);

} // namespace panbooru::core
