#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

namespace panbooru::core
{

/// Pure planning half of `prefetch.ts`: which URLs to warm, in which order. Executing the plan
/// (GET into the image cache, HEAD for video) is the caller's job; keep a `WarmedSet` so a
/// request is issued once. Storage keys keep the web names; the app stores them in QSettings.

inline constexpr const char *preloadKey = "panbooru-preload-count";
inline constexpr int preloadDefault = 3;
inline constexpr int preloadMin = 0;
inline constexpr int preloadMax = 20;
inline constexpr const char *viewerSizeKey = "panbooru-viewer-size";

enum class ViewerSize { Sample, Original };

/// "original" or "sample"; anything else (or none) is `Sample`.
ViewerSize parseViewerSize(const std::optional<QString> &raw);

struct WarmRequest {
    QString method; // "GET" or "HEAD"
    QString url;
    bool operator==(const WarmRequest &other) const = default;
};

/// Remembers issued requests so each `METHOD url` is warmed once.
class WarmedSet
{
public:
    /// True the first time a request is seen.
    bool claim(const WarmRequest &request);
    QList<WarmRequest> claimAll(const QList<WarmRequest> &requests);
    void clear() { m_seen.clear(); }

private:
    QSet<QString> m_seen;
};

/// `base` plus `recipe=...` joined with `?` or `&`.
QString withRecipe(const QString &base, const QString &recipe);
/// `/api/library/originals/<id>` for library posts, `/api/media/<ref>` otherwise, empty if none.
QString mediaBaseFor(const QString &id, const QString &mediaRef, bool library);
/// Requests to warm one media base, in order (port of `warmMedia`).
QList<WarmRequest> warmMediaPlan(const QString &base, const QString &kind, const QString &mediaType,
                                 ViewerSize viewerSize);
/// Neighbors in travel direction first, then one behind so reverse navigation stays warm.
QList<int> neighborOffsets(double direction, double count);
/// Clamped preload count from the stored text; `preloadDefault` when unset or not a number.
int parsePreloadCount(const std::optional<QString> &raw);

/// The fields of a post that prefetching needs.
struct PrefetchPost {
    QString id;
    QString mediaRef;
    QString kind;
    QString mediaType;
    QStringList tags;
};

struct PostWarmPlan {
    QString postId;
    QStringList tags; // tag names to warm through the tag-meta cache
    QList<WarmRequest> requests;
};

/// Plan for one post (port of `warmExplorationPost`).
PostWarmPlan warmPostPlan(const PrefetchPost &post, bool library, ViewerSize viewerSize);
/// Plan for the viewer's current post and its neighbors, in warm order (port of
/// `neighborPrefetch`). Indices outside `posts` are skipped.
QList<PostWarmPlan> neighborPlan(const QList<PrefetchPost> &posts, const QString &id,
                                 double direction, double count, bool library,
                                 ViewerSize viewerSize);

} // namespace panbooru::core
