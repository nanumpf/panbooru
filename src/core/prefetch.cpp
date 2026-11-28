#include "core/prefetch.h"

#include "core/playable.h"

#include <QUrl>
#include <algorithm>

#include <cmath>

namespace panbooru::core
{

namespace
{

const QString libraryOriginals = QStringLiteral("/api/library/originals/");

double jsRound(double value)
{
    return std::floor(value + 0.5);
}

} // namespace

ViewerSize parseViewerSize(const std::optional<QString> &raw)
{
    return raw && *raw == QStringLiteral("original") ? ViewerSize::Original : ViewerSize::Sample;
}

bool WarmedSet::claim(const WarmRequest &request)
{
    const QString key = request.method + QLatin1Char(' ') + request.url;
    if (m_seen.contains(key))
        return false;
    m_seen.insert(key);
    return true;
}

QList<WarmRequest> WarmedSet::claimAll(const QList<WarmRequest> &requests)
{
    QList<WarmRequest> fresh;
    for (const WarmRequest &request : requests) {
        if (claim(request))
            fresh.append(request);
    }
    return fresh;
}

QString withRecipe(const QString &base, const QString &recipe)
{
    return base + (base.contains(QLatin1Char('?')) ? QLatin1Char('&') : QLatin1Char('?')) +
           QStringLiteral("recipe=") + recipe;
}

QString mediaBaseFor(const QString &id, const QString &mediaRef, bool library)
{
    if (library)
        return libraryOriginals + QString::fromUtf8(QUrl::toPercentEncoding(id, "!*'()"));
    if (mediaRef.isEmpty())
        return {};
    return QStringLiteral("/api/media/") + mediaRef;
}

QList<WarmRequest> warmMediaPlan(const QString &base, const QString &kind, const QString &mediaType,
                                 ViewerSize viewerSize)
{
    if (base.isEmpty())
        return {};
    const auto get = [](const QString &url) { return WarmRequest{QStringLiteral("GET"), url}; };
    const bool library = base.contains(libraryOriginals);
    if (kind == QStringLiteral("video")) {
        return {
            get(withRecipe(base, library ? QStringLiteral("thumb") : QStringLiteral("display"))),
            {QStringLiteral("HEAD"), base}};
    }
    if (library || isAnimatedMedia(mediaType))
        return {get(withRecipe(base, QStringLiteral("thumb"))), get(base)};
    QList<WarmRequest> plan{get(withRecipe(base, QStringLiteral("sample")))};
    if (viewerSize == ViewerSize::Original)
        plan.append(get(base));
    plan.append(get(withRecipe(base, QStringLiteral("thumb"))));
    return plan;
}

QList<int> neighborOffsets(double direction, double count)
{
    const int ahead = int(std::max(0.0, std::min(double(preloadMax), jsRound(count))));
    if (ahead == 0)
        return {};
    const int sign = direction >= 0 ? 1 : -1;
    QList<int> offsets;
    for (int step = 1; step <= ahead; ++step)
        offsets.append(sign * step);
    offsets.append(-sign);
    return offsets;
}

int parsePreloadCount(const std::optional<QString> &raw)
{
    if (!raw || raw->isEmpty())
        return preloadDefault;
    bool ok = false;
    const double value = raw->trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(value))
        return preloadDefault;
    return int(std::min(double(preloadMax), std::max(double(preloadMin), jsRound(value))));
}

PostWarmPlan warmPostPlan(const PrefetchPost &post, bool library, ViewerSize viewerSize)
{
    return {post.id, post.tags,
            warmMediaPlan(mediaBaseFor(post.id, post.mediaRef, library), post.kind, post.mediaType,
                          viewerSize)};
}

QList<PostWarmPlan> neighborPlan(const QList<PrefetchPost> &posts, const QString &id,
                                 double direction, double count, bool library,
                                 ViewerSize viewerSize)
{
    qsizetype at = -1;
    for (qsizetype i = 0; i < posts.size(); ++i) {
        if (posts[i].id == id) {
            at = i;
            break;
        }
    }
    QList<PostWarmPlan> plans;
    const auto add = [&](qsizetype index) {
        if (index >= 0 && index < posts.size())
            plans.append(warmPostPlan(posts[index], library, viewerSize));
    };
    add(at);
    for (const int offset : neighborOffsets(direction, count))
        add(at + offset);
    return plans;
}

} // namespace panbooru::core
