#include "tasklogic.h"

#include <QJsonValue>
#include <algorithm>
#include <cmath>

using namespace panbooru::core;

namespace
{
int percentOrNone(const std::optional<int> &v)
{
    return v ? *v : -1;
}
} // namespace

QVariantMap TaskLogic::view(const ImportTask &task) const
{
    const std::optional<int> progress = importProgress(task);
    return {
        {"id", task.id},
        {"state", task.state},
        {"source", task.source},
        {"operation", task.operation},
        {"title", importTitle(task)},
        {"stateText", importState(task)},
        {"percent", percentOrNone(progress)},
        {"now", importVisited(task)},
        {"max", task.total ? *task.total : 0},
        {"detail", importDetailParts(task).text},
        {"detailEnd", importDetailParts(task).end},
        {"failure", importFailure(task.error)},
        {"failedCount", importCount(task)},
        {"tone", task.state == "failed"   ? "failed"
                 : task.state == "paused" ? "paused"
                                          : "running"},
    };
}

QVariantMap TaskLogic::importView(const QVariant &json) const
{
    return view(importTaskFromJson(QJsonValue::fromVariant(json)));
}

void TaskLogic::reset()
{
    m_last = {};
    m_tracker = {};
    m_sawActivity = false;
}

QVariantMap TaskLogic::update(const QVariant &data)
{
    const TaskSnapshot snap = taskSnapshotFromJson(QJsonValue::fromVariant(data));

    // Change tracking for page reloads.
    QList<JobChangeTracker::Entry> entries;
    for (const auto &j : snap.jobs)
        entries.push_back({j.id, j.state});
    for (const auto &i : snap.imports)
        entries.push_back({i.id, i.state});
    const bool reload = m_tracker.update(entries);

    // Imports that vanished since the last snapshot.
    QVariantList finished;
    QSet<QString> present;
    for (const auto &i : snap.imports)
        present.insert(i.id);
    for (const auto &old : m_last.imports) {
        if (importActive(old) && !present.contains(old.id) && !m_stopped.contains(old.id))
            finished.append(view(old));
    }
    // Forget cancelled ids that are gone.
    for (const auto &old : m_last.imports)
        if (!present.contains(old.id))
            m_stopped.take(old.id);

    const bool downloadsEnded = std::any_of(m_last.jobs.begin(), m_last.jobs.end(), jobActive) &&
                                !std::any_of(snap.jobs.begin(), snap.jobs.end(), jobActive);

    QList<ImportTask> running, failedImports;
    QVariantList importViews;
    for (const auto &i : snap.imports) {
        importViews.append(view(i));
        if (importActive(i))
            running.append(i);
        if (i.state == "failed")
            failedImports.append(i);
    }
    QList<DownloadJob> activeJobs, failedJobs;
    for (const auto &j : snap.jobs) {
        if (jobActive(j))
            activeJobs.append(j);
        if (j.state == "failed")
            failedJobs.append(j);
    }
    const int failureCount = int(failedImports.size() + failedJobs.size());

    // Mean percent over measurable parts.
    QList<int> parts;
    if (!snap.jobs.isEmpty())
        if (auto p = transferPercent(snap.transfer))
            parts.append(*p);
    for (const auto &i : running)
        if (auto p = importProgress(i))
            parts.append(*p);
    int percent = -1;
    if (!parts.isEmpty()) {
        double sum = 0;
        for (int p : parts)
            sum += p;
        percent = int(std::round(sum / parts.size()));
    }
    const bool runningAny = std::any_of(running.begin(), running.end(), importRunning);
    const bool indeterminate = percent < 0 && (!activeJobs.isEmpty() || runningAny);

    // The bar lays these out in three slots: caption (left), captionFailed, captionEnd (right).
    QString caption;
    QString captionEnd;
    QString captionFailed;
    bool captionEndIsProgress = false; // a count or percent the meter also shows (may be dropped)
    const QString failedText =
        failureCount ? QStringLiteral("%1 failed").arg(failureCount) : QString();
    if (running.size() == 1) {
        const auto &t = running.first();
        caption = importTitle(t);
        captionEnd = t.state == "paused" ? QStringLiteral("Paused") : importShort(t);
        captionEndIsProgress = t.state != "paused";
        captionFailed = failedText;
    } else if (running.size() > 1) {
        QList<int> ip;
        for (const auto &i : running)
            if (auto p = importProgress(i))
                ip.append(*p);
        if (!ip.isEmpty()) {
            double s = 0;
            for (int p : ip)
                s += p;
            captionEnd = QStringLiteral("%1%").arg(int(std::round(s / ip.size())));
            captionEndIsProgress = true;
        }
        caption = QStringLiteral("%1 imports").arg(running.size());
        captionFailed = failedText;
    } else if (!activeJobs.isEmpty()) {
        caption = QStringLiteral("Downloading originals");
        captionFailed = failedText;
    } else if (failureCount == 1) {
        caption = failedImports.isEmpty() ? QStringLiteral("A download failed")
                                          : importTitle(failedImports.first()) + " failed";
    } else if (failureCount > 1) {
        caption = QStringLiteral("%1 tasks failed").arg(failureCount);
    } else {
        caption = QStringLiteral("Background tasks");
    }

    // Downloads card.
    QVariantMap downloads;
    if (!activeJobs.isEmpty()) {
        int dp = -1;
        if (auto p = transferPercent(snap.transfer)) {
            dp = *p;
        } else {
            double ratio = 0;
            for (const auto &j : activeJobs)
                ratio += j.progress;
            ratio /= activeJobs.size();
            if (ratio > 0)
                dp = int(std::round(ratio * 100));
        }
        downloads = {
            {"count", int(activeJobs.size())},
            {"percent", dp},
            {"detail", snap.transfer ? transferDetail(*snap.transfer) : QString()},
            // Split parts of `detail` so the card can lay them out in fixed slots.
            {"sizes", snap.transfer && snap.transfer->total > 0
                          ? QStringLiteral("%1 of %2").arg(formatBytes(snap.transfer->loaded),
                                                           formatBytes(snap.transfer->total))
                          : QString()},
            {"rate", snap.transfer && snap.transfer->bytesPerSecond > 0
                         ? formatBytes(snap.transfer->bytesPerSecond) + QStringLiteral("/s")
                         : QString()},
            {"jobId", activeJobs.size() == 1 && activeJobs.first().state != "leased"
                          ? activeJobs.first().id
                          : QString()},
        };
    }
    QVariantList failedJobViews;
    for (int i = 0; i < std::min<qsizetype>(4, failedJobs.size()); ++i)
        failedJobViews.append(
            QVariantMap{{"id", failedJobs[i].id}, {"error", downloadFailure(failedJobs[i].error)}});
    QVariantList allFailedIds;
    for (const auto &j : failedJobs)
        allFailedIds.append(j.id);

    const bool active = !activeJobs.isEmpty() || !running.isEmpty();
    const bool failed = failureCount > 0;
    const bool completed = !finished.isEmpty() || (downloadsEnded && !m_suppress);
    if (!active && !failed)
        m_suppress = false;

    m_last = snap;

    return {
        {"reload", reload},
        {"active", active},
        {"failed", failed},
        {"completed", completed},
        {"finished", finished},
        {"imports", importViews},
        {"downloads", downloads},
        {"failedJobs", failedJobViews},
        {"failedJobIds", allFailedIds},
        {"failedJobCount", int(failedJobs.size())},
        {"failedExtra", int(std::max<qsizetype>(0, failedJobs.size() - 4))},
        {"caption", caption},
        {"captionEnd", captionEnd},
        {"captionFailed", captionFailed},
        {"captionEndIsProgress", captionEndIsProgress},
        {"percent", percent},
        {"indeterminate", indeterminate},
        {"pausable", runningAny},
        {"resumable", std::any_of(snap.imports.begin(), snap.imports.end(),
                                  [](const ImportTask &t) { return t.state == "paused"; })},
        {"failureCount", failureCount},
        {"empty", snap.imports.isEmpty() && activeJobs.isEmpty() && failedJobs.isEmpty()},
    };
}
