#include "datewalk.h"

#include <QDateTime>
#include <algorithm>
#include <cmath>
#include <memory>

namespace panbooru::backend
{

namespace
{
constexpr int kResolvedCap = 512;

qint64 clampId(qint64 id, qint64 lo, qint64 hi)
{
    return std::min(hi, std::max(lo, id));
}
} // namespace

DateWalk::DateWalk(qint64 instant, DateWalkDeps deps, std::function<void(InstantResult)> done,
                   QObject *parent)
    : QObject(parent), m_instant(instant), m_deps(std::move(deps)), m_done(std::move(done))
{
}

void DateWalk::finish(InstantResult r)
{
    if (m_finished)
        return;
    m_finished = true;
    if (r.status == InstantResult::Status::Found && m_deps.resolved) {
        if (m_deps.resolved->size() >= kResolvedCap)
            m_deps.resolved->erase(m_deps.resolved->begin());
        m_deps.resolved->insert(m_instant, r.id);
    }
    auto done = std::move(m_done);
    done(r);
    deleteLater();
}

void DateWalk::start()
{
    if (m_deps.resolved && m_deps.resolved->contains(m_instant)) {
        InstantResult r;
        r.status = InstantResult::Status::Found;
        r.id = m_deps.resolved->value(m_instant);
        finish(r);
        return;
    }
    m_deps.loadSamples(m_instant, [this](std::optional<DatePost> before,
                                         std::optional<DatePost> after) {
        m_before = before;
        m_after = after;
        samplesLoaded();
    });
}

void DateWalk::samplesLoaded()
{
    m_low = m_before ? m_before->id : 0;
    m_lowAt = m_before ? std::optional<qint64>(m_before->postedAt) : std::nullopt;
    if (m_after && m_after->id > m_low) {
        m_known = m_after->id;
        m_highAt = m_after->postedAt;
        beginBracket();
        return;
    }
    if (m_deps.newest && m_deps.newestAt && m_deps.newest->has_value() &&
        QDateTime::currentMSecsSinceEpoch() - *m_deps.newestAt < kNewestTtlMs) {
        haveNewest(**m_deps.newest);
        return;
    }
    m_deps.fetchPosts(std::nullopt, 1, [this](bool ok, QList<DatePost> posts) {
        if (!ok || posts.isEmpty()) {
            finish({InstantResult::Status::Upstream, 0, 0});
            return;
        }
        const DatePost newest = posts.first();
        if (m_deps.newest && m_deps.newestAt) {
            *m_deps.newest = newest;
            *m_deps.newestAt = QDateTime::currentMSecsSinceEpoch();
        }
        if (m_deps.putSamples)
            m_deps.putSamples({newest});
        haveNewest(newest);
    });
}

void DateWalk::haveNewest(const DatePost &newest)
{
    if (newest.postedAt < m_instant) {
        finish({InstantResult::Status::BeyondNewest, 0, newest.id});
        return;
    }
    m_known = newest.id;
    m_highAt = newest.postedAt;
    if (m_before && m_before->id < m_known) {
        m_low = m_before->id;
        m_lowAt = m_before->postedAt;
    } else {
        m_low = 0;
        m_lowAt = std::nullopt;
    }
    beginBracket();
}

void DateWalk::beginBracket()
{
    m_high = m_known;
    m_step = 0;
    step();
}

/// Where the instant should sit if posts arrived evenly between the bracket's ends.
std::optional<qint64> DateWalk::guess() const
{
    if (!m_lowAt || m_highAt <= *m_lowAt)
        return std::nullopt;
    const double ratio = std::min(1.0, std::max(0.0, double(m_instant - *m_lowAt) /
                                                         double(m_highAt - *m_lowAt)));
    return m_low + qint64(std::llround(ratio * double(m_high - m_low)));
}

void DateWalk::step()
{
    if (m_known <= m_low + 1 || m_high <= m_low || m_low >= m_known) {
        finish({InstantResult::Status::Found, m_known, 0});
        return;
    }
    if (m_step >= kWalkStepCap) {
        finish({InstantResult::Status::Exhausted, 0, 0});
        return;
    }
    const qint64 span = m_high - m_low;
    const std::optional<qint64> target = m_aim ? guess() : std::nullopt;
    if (span > kWalkWideSpan)
        wideRound(span, target);
    else
        pageRound(target);
}

void DateWalk::wideRound(qint64 span, std::optional<qint64> target)
{
    // Latency dominates, so probe several ids at once with one post each.
    QList<qint64> ids;
    if (target) {
        const qint64 spread =
            std::max<qint64>(kWalkPageLimit / 2, (span + m_focus - 1) / m_focus);
        const double middle = (kWalkParallel - 1) / 2.0;
        for (int i = 0; i < kWalkParallel; ++i) {
            const qint64 id = clampId(
                qint64(std::llround(double(*target) + (i - middle) * double(spread))), m_low + 1,
                m_high - 1);
            if (!ids.contains(id))
                ids.append(id);
        }
    } else {
        for (int i = 0; i < kWalkParallel; ++i)
            ids.append(m_low + (span * (i + 1) + kWalkParallel) / (kWalkParallel + 1));
    }
    struct Round {
        int pending = 0;
        bool failed = false;
        QList<std::optional<DatePost>> found;
    };
    auto round = std::make_shared<Round>();
    round->pending = int(ids.size());
    round->found.resize(ids.size());
    for (int i = 0; i < ids.size(); ++i) {
        m_deps.fetchPosts(ids.at(i), 1, [=, this](bool ok, QList<DatePost> posts) {
            if (!ok)
                round->failed = true;
            else if (!posts.isEmpty())
                round->found[i] = posts.first();
            if (--round->pending > 0)
                return;
            if (round->failed) {
                finish({InstantResult::Status::Upstream, 0, 0});
                return;
            }
            QList<DatePost> seen;
            for (const auto &p : round->found)
                if (p)
                    seen.append(*p);
            if (!seen.isEmpty() && m_deps.putSamples)
                m_deps.putSamples(seen);
            const qint64 prevLow = m_low;
            const qint64 prevHigh = m_high;
            int edge = -1;
            for (int k = 0; k < round->found.size(); ++k) {
                if (round->found[k] && round->found[k]->postedAt >= m_instant) {
                    edge = k;
                    break;
                }
            }
            const int upto = edge < 0 ? int(round->found.size()) : edge;
            for (int k = 0; k < upto; ++k) {
                const auto &p = round->found[k];
                if (p && p->id > m_low) {
                    m_low = p->id;
                    m_lowAt = p->postedAt;
                }
            }
            if (edge >= 0) {
                const DatePost &p = *round->found[edge];
                m_known = std::min(m_known, p.id);
                m_high = p.id == ids.at(edge) ? p.id : ids.at(edge) - 1;
                m_highAt = p.postedAt;
            }
            if (m_low == prevLow && m_high == prevHigh) {
                finish({InstantResult::Status::Found, m_known, 0});
                return;
            }
            // A guess that barely shrank the bracket was off. Aim again from the tighter ends,
            // but after two misses in a row spread evenly for a round to guarantee progress.
            const bool hit = double(m_high - m_low) <= double(span) / (kWalkParallel + 1);
            if (target) {
                m_focus = hit ? m_focus * kAimFocusGrowth : kAimFocusStart;
                m_misses = hit ? 0 : m_misses + 1;
            } else {
                m_misses = 0;
            }
            m_aim = m_misses < 2;
            ++m_step;
            step();
        });
    }
}

void DateWalk::pageRound(std::optional<qint64> target)
{
    const qint64 centre = target ? *target : (m_low + m_high) / 2 + kWalkPageLimit / 2;
    const qint64 start =
        clampId(centre - kWalkPageLimit / 2, m_low + 1, std::max(m_low + 1, m_high - 1));
    m_deps.fetchPosts(start, kWalkPageLimit, [this, start](bool ok, QList<DatePost> page) {
        if (!ok) {
            finish({InstantResult::Status::Upstream, 0, 0});
            return;
        }
        if (!page.isEmpty() && m_deps.putSamples)
            m_deps.putSamples(page);
        if (page.isEmpty()) {
            finish({InstantResult::Status::Found, m_known, 0});
            return;
        }
        const DatePost first = page.first();
        const DatePost last = page.last();
        int edge = -1;
        for (int k = 0; k < page.size(); ++k) {
            if (page.at(k).postedAt >= m_instant) {
                edge = k;
                break;
            }
        }
        if (edge > 0) {
            finish({InstantResult::Status::Found, page.at(edge).id, 0});
            return;
        }
        const qint64 prevLow = m_low;
        const qint64 prevHigh = m_high;
        if (edge == 0) {
            m_known = std::min(m_known, first.id);
            m_high = first.id == start ? start : start - 1;
            m_highAt = first.postedAt;
        } else {
            m_low = last.id;
            m_lowAt = last.postedAt;
        }
        if (m_low == prevLow && m_high == prevHigh) {
            finish({InstantResult::Status::Found, m_known, 0});
            return;
        }
        ++m_step;
        step();
    });
}

} // namespace panbooru::backend
