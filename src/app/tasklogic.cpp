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

const QString kTagCheckTitle = QStringLiteral("Checking tags for safe mode");

/// The tag check's card, or empty when `data` has none running.
QVariantMap tagCheckView(const QVariant &data)
{
    const QVariantMap t = data.toMap();
    const double total = t.value("total").toDouble();
    if (t.isEmpty() || total <= 0)
        return {};
    const double checked = std::clamp(t.value("checked").toDouble(), 0.0, total);
    const int percent = std::clamp(int(std::round(checked / total * 100)), 0, 99);
    return {{"title", kTagCheckTitle},
            {"stateText", QStringLiteral("%1%").arg(percent)},
            {"percent", percent},
            {"detail", QStringLiteral("%1 of %2 tags").arg(formatCount(checked), formatCount(total))}};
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
    const int percent = downloadPercent(d);
    const QString stateText = state == QLatin1String("failed")   ? QStringLiteral("Failed")
                              : state == QLatin1String("paused") ? QStringLiteral("Paused")
                              : state == QLatin1String("done")   ? QStringLiteral("Completed")
                              : state == QLatin1String("queued") ? QStringLiteral("Queued")
                              : percent >= 0 ? QStringLiteral("%1%").arg(percent)
                                             : QString();
    return {
        {"id", d.value("id")},
        {"title", downloadTitle(d)},
        {"name", d.value("name")},
        {"folderName", d.value("folderName")},
        {"state", state},
        {"tone", tone},
        {"percent", percent},
        {"stateText", stateText},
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
QString originalsTitle(qsizetype count)
{
    return count == 1 ? QStringLiteral("Downloading 1 original")
                      : QStringLiteral("Downloading %1 originals").arg(count);
}

/// Failed original downloads, one group per message shown (errors that read the same share a
/// group), in order of first appearance. Each group
/// names up to kGroupPosts posts (thumbnail and Gelbooru id) and acts on all of its job ids.
constexpr int kGroupPosts = 6;
QVariantList failedGroups(const QList<DownloadJob> &failed, const QHash<QString, QVariantMap> &raw)
{
    QStringList order;
    QHash<QString, QVariantMap> groups;
    for (const DownloadJob &j : failed) {
        const QString key = downloadFailure(j.error);
        if (!groups.contains(key)) {
            order << key;
            groups.insert(key, {{"key", key},
                                {"message", downloadFailure(j.error)},
                                {"ids", QVariantList()},
                                {"posts", QVariantList()}});
        }
        QVariantMap &g = groups[key];
        QVariantList ids = g.value("ids").toList();
        ids << j.id;
        g.insert("ids", ids);
        QVariantList posts = g.value("posts").toList();
        if (posts.size() < kGroupPosts) {
            const QVariantMap r = raw.value(j.id);
            posts << QVariantMap{{"jobId", j.id},
                                 {"itemId", j.itemId},
                                 {"postId", r.value("postId").toString()},
                                 {"blacklisted", r.value("blacklisted").toBool()}};
            g.insert("posts", posts);
        }
    }
    QVariantList out;
    for (const QString &key : std::as_const(order)) {
        QVariantMap g = groups.value(key);
        const qsizetype n = g.value("ids").toList().size();
        const QVariantList posts = g.value("posts").toList();
        const QString postId = posts.isEmpty() ? QString() : posts.first().toMap().value("postId").toString();
        g.insert("count", int(n));
        g.insert("extra", int(n - posts.size()));
        g.insert("title", n == 1 ? (postId.isEmpty() ? QStringLiteral("1 original")
                                                     : QStringLiteral("Original of post %1").arg(postId))
                                 : QStringLiteral("%1 originals").arg(n));
        out << g;
    }
    return out;
}

/// "2 running, 1 paused, 1 failed" for the popover header; "Background tasks" when all are 0.
QString summaryText(int running, int queued, int paused, int failed)
{
    QStringList parts;
    if (running)
        parts << QStringLiteral("%1 running").arg(running);
    if (queued)
        parts << QStringLiteral("%1 queued").arg(queued);
    if (paused)
        parts << QStringLiteral("%1 paused").arg(paused);
    if (failed)
        parts << QStringLiteral("%1 failed").arg(failed);
    return parts.isEmpty() ? QStringLiteral("Background tasks") : parts.join(QStringLiteral(", "));
}
} // namespace

QVariantMap TaskLogic::view(const ImportTask &task, const QVariantMap &raw) const
{
    const std::optional<int> progress = importProgress(task);
    // Why the import's own booru can't be asked (jobs::ownerMessage).
    const QString message = raw.value("message").toString();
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
        {"failure", message.isEmpty() ? importFailure(task.error) : message},
        {"failedCount", importCount(task)},
        {"tone", task.state == "failed"   ? "failed"
                 : task.state == "paused" ? "paused"
                                          : "running"},
        {"destinationKind", raw.value("destinationKind")},
        {"albumId", raw.value("albumId")},
    };
}

QVariantMap TaskLogic::importView(const QVariant &json) const
{
    return view(importTaskFromJson(QJsonValue::fromVariant(json)), json.toMap());
}

void TaskLogic::reset()
{
    m_last = {};
    m_lastRaw.clear();
    m_doneDownloads.clear();
    m_downloadsSeen = false;
    m_tagCheckSeen = false;
    m_tracker = {};
    m_sawActivity = false;
}

QVariantMap TaskLogic::update(const QVariant &data)
{
    const TaskSnapshot snap = taskSnapshotFromJson(QJsonValue::fromVariant(data));
    // Fields the core snapshot does not carry: a job's post, an import's destination album.
    QHash<QString, QVariantMap> rawJobs, rawImports;
    for (const QVariant &v : data.toMap().value("jobs").toList())
        rawJobs.insert(v.toMap().value("id").toString(), v.toMap());
    for (const QVariant &v : data.toMap().value("imports").toList())
        rawImports.insert(v.toMap().value("id").toString(), v.toMap());

    // Search downloads: native (no TypeScript original), straight from the service's views.
    QVariantList downloadViews;
    QVariantList finishedDownloads;
    QList<QVariantMap> activeDownloads, failedDownloads;
    for (const QVariant &value : data.toMap().value("searchDownloads").toList()) {
        const QVariantMap d = value.toMap();
        const QString id = d.value("id").toString();
        const QString state = d.value("state").toString();
        downloadViews.append(downloadView(d));
        if (downloadActive(d))
            activeDownloads.append(d);
        if (state == QLatin1String("failed"))
            failedDownloads.append(d);
        if (state != QLatin1String("done")) {
            m_doneDownloads.remove(id);
            continue;
        }
        // Newly done (rows already done when the bar first looked are not news).
        if (!m_doneDownloads.contains(id) && m_downloadsSeen)
            finishedDownloads.append(QVariantMap{
                {"id", id}, {"name", d.value("name")}, {"written", d.value("written")}});
        m_doneDownloads.insert(id);
    }
    m_downloadsSeen = true;
    const QVariantMap tagCheck = tagCheckView(data.toMap().value("tagCheck"));
    const bool tagCheckEnded = m_tagCheckSeen && tagCheck.isEmpty();
    m_tagCheckSeen = !tagCheck.isEmpty();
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
            finished.append(view(old, m_lastRaw.value(old.id)));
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
        importViews.append(view(i, rawImports.value(i.id)));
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
    if (!tagCheck.isEmpty())
        parts.append(tagCheck.value("percent").toInt());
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
    const qsizetype tasks = running.size() + activeDownloads.size() + (tagCheck.isEmpty() ? 0 : 1);
    if (!tagCheck.isEmpty() && tasks == 1) {
        caption = kTagCheckTitle;
        captionEnd = tagCheck.value("stateText").toString();
        captionEndIsProgress = true;
        captionFailed = failedText;
    } else if (activeDownloads.size() == 1 && tasks == 1) {
        // The same title and state text as the card.
        const QVariantMap &d = activeDownloads.first();
        const QString state = d.value("state").toString();
        caption = downloadTitle(d);
        captionEnd = downloadView(d).value("stateText").toString();
        captionEndIsProgress = state == QLatin1String("running") && downloadPercent(d) >= 0;
        captionFailed = failedText;
    } else if ((!activeDownloads.isEmpty() || !tagCheck.isEmpty()) && tasks > 1) {
        QList<int> tp;
        if (!tagCheck.isEmpty())
            tp.append(tagCheck.value("percent").toInt());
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
        // The same title and state text as the card ("Running" is what the meter already says).
        const auto &t = running.first();
        const QString state = importState(t);
        caption = importTitle(t);
        captionEnd = state == QLatin1String("Running") ? QString() : state;
        captionEndIsProgress = t.state == "leased" && importProgress(t).has_value();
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
        caption = originalsTitle(activeJobs.size());
        if (originals >= 0) {
            captionEnd = QStringLiteral("%1%").arg(originals);
            captionEndIsProgress = true;
        }
        captionFailed = failedText;
    } else if (failureCount == 1) {
        caption = !failedImports.isEmpty()     ? importTitle(failedImports.first()) + " failed"
                  : !failedDownloads.isEmpty() ? downloadTitle(failedDownloads.first()) + " failed"
                                               : QStringLiteral("An original failed");
    } else if (failureCount > 1) {
        caption = QStringLiteral("%1 tasks failed").arg(failureCount);
    } else {
        caption = QStringLiteral("Background tasks");
    }

    // Downloads card.
    QVariantMap downloads;
    if (!activeJobs.isEmpty()) {
        // One file: its bytes say more than "0 of 1". Several: the file count.
        const bool oneFile = activeJobs.size() == 1 && filesDone == 0;
        const QString bytes = oneFile && snap.transfer && snap.transfer->total > 0
                                  ? QStringLiteral("%1 of %2").arg(formatBytes(snap.transfer->loaded),
                                                                   formatBytes(snap.transfer->total))
                                  : QString();
        downloads = {
            {"count", int(activeJobs.size())},
            {"title", originalsTitle(activeJobs.size())},
            {"bytes", bytes},
            {"percent", originals},
            {"detail", snap.transfer ? transferDetail(*snap.transfer) : QString()},
            // Split parts of `detail` so the card can lay them out in fixed slots.
            {"sizes", QStringLiteral("%1 of %2")
                          .arg(formatCount(filesDone),
                               formatCount(filesDone + double(activeJobs.size())))},
            {"jobId", activeJobs.size() == 1 && activeJobs.first().state != "leased"
                          ? activeJobs.first().id
                          : QString()},
        };
    }
    QVariantList allFailedIds;
    for (const auto &j : failedJobs)
        allFailedIds.append(j.id);

    const bool active = !activeJobs.isEmpty() || !running.isEmpty() || !activeDownloads.isEmpty() ||
                        !tagCheck.isEmpty();
    const bool failed = failureCount > 0;
    const bool completed = !finished.isEmpty() || !finishedDownloads.isEmpty() || tagCheckEnded ||
                           (downloadsEnded && !m_suppress);
    if (!active && !failed)
        m_suppress = false;

    m_last = snap;
    m_lastRaw = rawImports;

    int runningCount = (activeJobs.isEmpty() ? 0 : 1) + (tagCheck.isEmpty() ? 0 : 1);
    int queuedCount = 0, pausedCount = 0;
    for (const auto &i : running)
        (i.state == "paused" ? pausedCount : i.state == "queued" ? queuedCount : runningCount)++;
    for (const QVariantMap &d : activeDownloads) {
        const QString state = d.value("state").toString();
        (state == QLatin1String("paused")   ? pausedCount
         : state == QLatin1String("queued") ? queuedCount
                                            : runningCount)++;
    }

    return {
        {"reload", reload},
        {"active", active},
        {"failed", failed},
        {"completed", completed},
        {"finished", finished},
        {"imports", importViews},
        {"downloads", downloads},
        {"failedGroups", failedGroups(failedJobs, rawJobs)},
        {"failedJobIds", allFailedIds},
        {"summary", summaryText(runningCount, queuedCount, pausedCount, failureCount)},
        {"caption", caption},
        {"captionEnd", captionEnd},
        {"captionFailed", captionFailed},
        {"captionEndIsProgress", captionEndIsProgress},
        {"percent", percent},
        {"indeterminate", indeterminate},
        {"searchDownloads", downloadViews},
        {"tagCheck", tagCheck},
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
