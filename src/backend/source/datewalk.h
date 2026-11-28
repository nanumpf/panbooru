#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <functional>
#include <optional>

namespace panbooru::backend
{

/// A post seen while probing: its id and the time Gelbooru says it was created.
struct DatePost {
    qint64 id = 0;
    qint64 postedAt = 0;
};

/// Everything a date walk needs from the outside, so the algorithm is testable without a
/// network. All callbacks may complete later, on the walk's thread.
struct DateWalkDeps {
    /// `minId` unset asks for the newest post, otherwise the next `limit` posts from `minId`,
    /// ascending. `ok` false means upstream failure.
    std::function<void(std::optional<qint64> minId, int limit,
                       std::function<void(bool ok, QList<DatePost>)>)>
        fetchPosts;
    /// Newest known post created before `instant`, and oldest created at or after it.
    std::function<void(qint64 instant,
                       std::function<void(std::optional<DatePost>, std::optional<DatePost>)>)>
        loadSamples;
    std::function<void(const QList<DatePost> &)> putSamples;
    /// Memo of resolved instants and the newest post (owned by the caller, outlives the walk).
    QHash<qint64, qint64> *resolved = nullptr;
    std::optional<DatePost> *newest = nullptr;
    qint64 *newestAt = nullptr;
};

struct InstantResult {
    enum class Status { Found, BeyondNewest, Upstream, Exhausted } status = Status::Upstream;
    qint64 id = 0;     ///< Found: the first post id at or after the instant.
    qint64 newest = 0; ///< BeyondNewest: id of the newest post.
};

constexpr int kWalkPageLimit = 100;
constexpr int kWalkStepCap = 40;
constexpr int kWalkParallel = 4;
constexpr int kAimFocusStart = 32;
constexpr int kAimFocusGrowth = 8;
constexpr qint64 kWalkWideSpan = 400;
constexpr qint64 kNewestTtlMs = 5 * 60 * 1000;

/// Finds the smallest existing post id created at or after `instant`. Ids grow with creation
/// time, so the walk shrinks an id bracket until a fetched page straddles the instant. Probes
/// aim where the bracket's own timestamps say the instant should be and fall back to even
/// spacing after two misses (port of the legacy `date-id.ts`, written asynchronously).
/// Deletes itself after calling `done`.
class DateWalk : public QObject
{
    Q_OBJECT
public:
    DateWalk(qint64 instant, DateWalkDeps deps, std::function<void(InstantResult)> done,
             QObject *parent = nullptr);
    void start();

private:
    void samplesLoaded();
    void haveNewest(const DatePost &newest);
    void beginBracket();
    void step();
    void wideRound(qint64 span, std::optional<qint64> target);
    void pageRound(std::optional<qint64> target);
    void finish(InstantResult r);
    std::optional<qint64> guess() const;

    qint64 m_instant;
    DateWalkDeps m_deps;
    std::function<void(InstantResult)> m_done;
    std::optional<DatePost> m_before;
    std::optional<DatePost> m_after;
    qint64 m_low = 0;
    std::optional<qint64> m_lowAt;
    qint64 m_high = 0;
    qint64 m_known = 0;
    qint64 m_highAt = 0;
    int m_step = 0;
    bool m_aim = true;
    int m_misses = 0;
    qint64 m_focus = kAimFocusStart;
    bool m_finished = false;
};

} // namespace panbooru::backend
