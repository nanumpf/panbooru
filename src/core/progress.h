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

// --- native additions (not in progress.ts) ---------------------------------------------------

/// The furthest position after the viewer moved: advances only while the view is tracking
/// progress (an album is armed for it); otherwise the stored frontier is kept as it is.
qint64 trackedFurthest(const ExplorationView &view, bool tracking);
/// The post open in the viewer when it is one of the view's posts: it becomes the last viewed.
std::optional<QString> viewedPostId(const ExplorationView &view);
/// Posts left after the frontier, when the total is known.
std::optional<qint64> progressLeft(const Progress &progress);
/// "312 of 477 reviewed · 165 left", or "312 reviewed" when the total is unknown.
QString reviewedTitle(const Progress &progress);

} // namespace panbooru::core
