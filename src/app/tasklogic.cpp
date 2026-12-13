#include "tasklogic.h"

#include "core/numberformat.h"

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
QString downloadTitle(const QVariantMap &d)
{
    return QStringLiteral("Download “%1”").arg(d.value("name").toString());
}

bool downloadActive(const QVariantMap &d)
{
    const QString state = d.value("state").toString();
    return state == QLatin1String("queued") || state == QLatin1String("running") ||
           state == QLatin1String("paused");
}

bool downloadRunning(const QVariantMap &d)
{
    const QString state = d.value("state").toString();
    return state == QLatin1String("queued") || state == QLatin1String("running");
}

/// written + skipped over total; -1 while the total is unknown, 100 once done.
int downloadPercent(const QVariantMap &d)
{
    if (d.value("state").toString() == QLatin1String("done"))
        return 100;
    if (!d.contains("total") || d.value("total").isNull())
        return -1;
    const double total = d.value("total").toDouble();
    if (total <= 0)
        return -1;
    const double counted = d.value("written").toDouble() + d.value("skipped").toDouble();
    return std::clamp(int(std::round(counted / total * 100)), 0, 99); // 100 only once done
}

/// Original downloads by count: files done in this batch plus each active file's own progress,
/// over all files in the batch. Every file weighs the same, whatever its size. -1 before
/// anything has moved.
int originalsPercent(const QList<DownloadJob> &active, double filesDone)
{
    const double files = filesDone + double(active.size());
    double counted = filesDone;
    for (const DownloadJob &j : active)
        counted += std::clamp(j.progress, 0.0, 1.0);
    if (files <= 0 || counted <= 0)
        return -1;
    return std::clamp(int(std::round(counted / files * 100)), 0, active.isEmpty() ? 100 : 99);
}

QVariantMap downloadView(const QVariantMap &d)
{
    const QString state = d.value("state").toString();
    const double written = d.value("written").toDouble();
    const double skipped = d.value("skipped").toDouble();
    const bool hasTotal = d.contains("total") && !d.value("total").isNull();
    const QString counted = formatCount(written + skipped);
    QStringList actions;
    QString tone;
    if (state == QLatin1String("paused")) {
        tone = QStringLiteral("paused");
        actions = {QStringLiteral("resume"), QStringLiteral("cancel")};
    } else if (state == QLatin1String("failed")) {
        tone = QStringLiteral("failed");
        actions = {QStringLiteral("retry"), QStringLiteral("dismiss")};
    } else if (state == QLatin1String("done")) {
        tone = QStringLiteral("done");
        actions = {QStringLiteral("show")};
        if (skipped > 0)
            actions << QStringLiteral("retry-skipped");
        actions << QStringLiteral("dismiss");
    } else {
        tone = QStringLiteral("running");
        actions = {QStringLiteral("pause"), QStringLiteral("cancel")};
    }
    return {
        {"id", d.value("id")},
        {"title", downloadTitle(d)},
        {"name", d.value("name")},
        {"folderName", d.value("folderName")},
        {"state", state},
        {"tone", tone},
        {"percent", downloadPercent(d)},
        {"detail",
         hasTotal
             ? QStringLiteral("%1 of %2").arg(counted, formatCount(d.value("total").toDouble()))
             : counted},
        {"detailEnd", formatBytes(d.value("bytes").toDouble())},
        {"failure", d.value("error")},
        {"written", int(written)},
        {"skipped", int(skipped)},
        {"actions", actions},
    };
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
    m_downloadStates.clear();
    m_downloadsSeen = false;
    m_tracker = {};
    m_sawActivity = false;
}

QVariantMap TaskLogic::update(const QVariant &data)
{
    const TaskSnapshot snap = taskSnapshotFromJson(QJsonValue::fromVariant(data));

    // Search downloads: native (no TypeScript original), straight from the service's views.
    QVariantList downloadViews;
    QVariantList finishedDownloads;
    QList<QVariantMap> activeDownloads, failedDownloads;
    QHash<QString, QString> downloadStates;
    for (const QVariant &value : data.toMap().value("searchDownloads").toList()) {
        const QVariantMap d = value.toMap();
        const QString id = d.value("id").toString();
        const QString state = d.value("state").toString();
        downloadStates.insert(id, state);
        downloadViews.append(downloadView(d));
        if (downloadActive(d))
            activeDownloads.append(d);
        if (state == QLatin1String("failed"))
            failedDownloads.append(d);
        // Done since the last snapshot (rows already done when the bar first looked are not news).
        if (state == QLatin1String("done") && m_downloadsSeen &&
            m_downloadStates.value(id) != state)
            finishedDownloads.append(QVariantMap{
                {"id", id}, {"name", d.value("name")}, {"written", d.value("written")}});
    }
    m_downloadStates = downloadStates;
    m_downloadsSeen = true;
    const bool downloadsRunning =
        std::any_of(activeDownloads.begin(), activeDownloads.end(), downloadRunning);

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
    const int failureCount = int(failedImports.size() + failedJobs.size() + failedDownloads.size());

    // Mean percent over measurable parts.
    QList<int> parts;
    const double filesDone =
        data.toMap().value("transfer").toMap().value("filesDone").toDouble();
    const int originals = activeJobs.isEmpty() ? -1 : originalsPercent(activeJobs, filesDone);
    if (originals >= 0)
        parts.append(originals);
    for (const auto &i : running)
        if (auto p = importProgress(i))
            parts.append(*p);
    for (const QVariantMap &d : activeDownloads)
        if (const int p = downloadPercent(d); p >= 0)
            parts.append(p);
    int percent = -1;
    if (!parts.isEmpty()) {
        double sum = 0;
        for (int p : parts)
            sum += p;
        percent = int(std::round(sum / parts.size()));
    }
    const bool runningAny =
        std::any_of(running.begin(), running.end(), importRunning) || downloadsRunning;
    const bool indeterminate = percent < 0 && (!activeJobs.isEmpty() || runningAny);

    // The bar lays these out in three slots: caption (left), captionFailed, captionEnd (right).
    QString caption;
    QString captionEnd;
    QString captionFailed;
    bool captionEndIsProgress = false; // a count or percent the meter also shows (may be dropped)
    const QString failedText =
        failureCount ? QStringLiteral("%1 failed").arg(failureCount) : QString();
    const qsizetype tasks = running.size() + activeDownloads.size();
    if (activeDownloads.size() == 1 && tasks == 1) {
        const QVariantMap &d = activeDownloads.first();
        const int p = downloadPercent(d);
        caption = downloadTitle(d);
        const bool paused = d.value("state").toString() == QLatin1String("paused");
        captionEnd = paused   ? QStringLiteral("Paused")
                     : p >= 0 ? QStringLiteral("%1%").arg(p)
                              : QString();
        captionEndIsProgress = !paused;
        captionFailed = failedText;
    } else if (!activeDownloads.isEmpty() && tasks > 1) {
        QList<int> tp;
        for (const auto &i : running)
            if (auto p = importProgress(i))
                tp.append(*p);
        for (const QVariantMap &d : activeDownloads)
            if (const int p = downloadPercent(d); p >= 0)
                tp.append(p);
        if (!tp.isEmpty()) {
            double s = 0;
            for (int p : tp)
                s += p;
            captionEnd = QStringLiteral("%1%").arg(int(std::round(s / tp.size())));
            captionEndIsProgress = true;
        }
        caption = QStringLiteral("%1 tasks").arg(tasks);
        captionFailed = failedText;
    } else if (running.size() == 1) {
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
        caption = !failedImports.isEmpty()     ? importTitle(failedImports.first()) + " failed"
                  : !failedDownloads.isEmpty() ? downloadTitle(failedDownloads.first()) + " failed"
                                               : QStringLiteral("A download failed");
    } else if (failureCount > 1) {
        caption = QStringLiteral("%1 tasks failed").arg(failureCount);
    } else {
        caption = QStringLiteral("Background tasks");
    }

    // Downloads card.
    QVariantMap downloads;
    if (!activeJobs.isEmpty()) {
        downloads = {
            {"count", int(activeJobs.size())},
            {"percent", originals},
            {"detail", snap.transfer ? transferDetail(*snap.transfer) : QString()},
            // Split parts of `detail` so the card can lay them out in fixed slots.
            {"sizes", QStringLiteral("%1 of %2")
                          .arg(formatCount(filesDone),
                               formatCount(filesDone + double(activeJobs.size())))},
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

    const bool active = !activeJobs.isEmpty() || !running.isEmpty() || !activeDownloads.isEmpty();
    const bool failed = failureCount > 0;
    const bool completed =
        !finished.isEmpty() || !finishedDownloads.isEmpty() || (downloadsEnded && !m_suppress);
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
        {"searchDownloads", downloadViews},
        {"finishedDownloads", finishedDownloads},
        {"pausable", runningAny},
        {"resumable", std::any_of(snap.imports.begin(), snap.imports.end(),
                                  [](const ImportTask &t) { return t.state == "paused"; }) ||
                          std::any_of(activeDownloads.begin(), activeDownloads.end(),
                                      [](const QVariantMap &d) {
                                          return d.value("state").toString() == "paused";
                                      })},
        {"failureCount", failureCount},
        {"empty", snap.imports.isEmpty() && activeJobs.isEmpty() && failedJobs.isEmpty() &&
                      downloadViews.isEmpty()},
    };
}
