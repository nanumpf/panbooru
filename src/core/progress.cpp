#include "core/progress.h"

#include <algorithm>
#include <cmath>

#include "core/numberformat.h"

namespace panbooru::core
{

qint64 positionOf(const ExplorationView &view)
{
    if (view.mode != ViewMode::Viewer || !view.postId || view.postId->isEmpty())
        return 0;
    for (qsizetype i = 0; i < view.posts.size(); ++i)
        if (view.posts.at(i).toObject().value("id").toString() == *view.postId)
            return i + 1;
    return 0;
}

qint64 advancedFurthest(const ExplorationView &view)
{
    return std::max<qint64>(view.furthest.value_or(0), positionOf(view));
}

std::optional<QJsonObject> furthestPost(const ExplorationView &view)
{
    const qint64 furthest = view.furthest.value_or(0);
    if (furthest <= 0 || furthest > view.posts.size())
        return std::nullopt;
    return view.posts.at(furthest - 1).toObject();
}

std::optional<Progress> progressOf(const ExplorationView &view)
{
    const qint64 furthest = view.furthest.value_or(0);
    if (furthest <= 0)
        return std::nullopt;
    Progress progress;
    progress.furthest = furthest;
    progress.known = view.total.value_or(0) >= furthest;
    progress.total = progress.known ? *view.total : std::max<qint64>(view.posts.size(), furthest);
    progress.percent =
        int(std::min<double>(100, std::floor(double(furthest) / double(progress.total) * 100)));
    return progress;
}

ProgressText progressText(const Progress &progress)
{
    ProgressText text;
    text.count = formatCount(double(progress.furthest));
    if (!progress.known) {
        text.title = QStringLiteral("%1 viewed").arg(text.count);
        return text;
    }
    text.hasTotal = true;
    text.total = formatCount(double(progress.total));
    text.title =
        QStringLiteral("%1% · %2 of %3 viewed").arg(progress.percent).arg(text.count, text.total);
    return text;
}

qint64 trackedFurthest(const ExplorationView &view, bool tracking)
{
    return tracking ? advancedFurthest(view) : view.furthest.value_or(0);
}

std::optional<QString> viewedPostId(const ExplorationView &view)
{
    if (positionOf(view) <= 0)
        return std::nullopt;
    return view.postId;
}

std::optional<qint64> progressLeft(const Progress &progress)
{
    if (!progress.known)
        return std::nullopt;
    return std::max<qint64>(0, progress.total - progress.furthest);
}

QString reviewedTitle(const Progress &progress)
{
    const QString count = formatCount(double(progress.furthest));
    const auto left = progressLeft(progress);
    if (!left)
        return QStringLiteral("%1 reviewed").arg(count);
    return QStringLiteral("%1 of %2 reviewed · %3 left")
        .arg(count, formatCount(double(progress.total)), formatCount(double(*left)));
}

} // namespace panbooru::core
