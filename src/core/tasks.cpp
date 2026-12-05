#include "core/tasks.h"

#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>
#include <cmath>

#include "core/numberformat.h"

namespace panbooru::core
{

namespace
{

std::optional<double> optionalNumber(const QJsonValue &value)
{
    if (value.isDouble())
        return value.toDouble();
    return std::nullopt;
}

QString orderedNoun(const ImportTask &task)
{
    return task.operation == QLatin1String("remove") ? QStringLiteral("removed")
                                                     : QStringLiteral("added");
}

} // namespace

DownloadJob downloadJobFromJson(const QJsonValue &value)
{
    const QJsonObject object = value.toObject();
    DownloadJob job;
    job.id = object.value("id").toString();
    job.state = object.value("state").toString();
    job.progress = object.value("progress").toDouble();
    job.error = object.value("error").toString();
    job.itemId = object.value("itemId").toString();
    return job;
}

ImportTask importTaskFromJson(const QJsonValue &value)
{
    const QJsonObject object = value.toObject();
    ImportTask task;
    task.id = object.value("id").toString();
    task.state = object.value("state").toString();
    task.operation = object.value("operation").toString() == QLatin1String("remove")
                         ? QStringLiteral("remove")
                         : QStringLiteral("add");
    task.source = object.value("source").toString() == QLatin1String("gelbooru-favorites")
                      ? QStringLiteral("gelbooru-favorites")
                      : QStringLiteral("query");
    task.destinationName = object.value("destinationName").toString();
    task.addedCount = object.value("addedCount").toDouble();
    task.examined = optionalNumber(object.value("examined"));
    task.total = optionalNumber(object.value("total"));
    task.stage = object.value("stage").toString();
    task.error = object.value("error").toString();
    return task;
}

TaskSnapshot taskSnapshotFromJson(const QJsonValue &data)
{
    const QJsonObject object = data.toObject();
    TaskSnapshot snapshot;
    for (const QJsonValue &job : object.value("jobs").toArray())
        snapshot.jobs.append(downloadJobFromJson(job));
    for (const QJsonValue &task : object.value("imports").toArray())
        snapshot.imports.append(importTaskFromJson(task));
    if (object.value("transfer").isObject()) {
        const QJsonObject transfer = object.value("transfer").toObject();
        snapshot.transfer = DownloadTransfer{transfer.value("loaded").toDouble(),
                                             transfer.value("total").toDouble(),
                                             transfer.value("bytesPerSecond").toDouble()};
    }
    return snapshot;
}

bool jobActive(const DownloadJob &job)
{
    return job.state == QLatin1String("queued") || job.state == QLatin1String("leased") ||
           job.state == QLatin1String("retry");
}

bool importActive(const ImportTask &task)
{
    return task.state == QLatin1String("queued") || task.state == QLatin1String("leased") ||
           task.state == QLatin1String("paused");
}

bool importRunning(const ImportTask &task)
{
    return task.state == QLatin1String("queued") || task.state == QLatin1String("leased");
}

QString formatBytes(double value)
{
    static const char *units[] = {"B", "KB", "MB", "GB"};
    double size = std::max(0.0, value);
    int unit = 0;
    while (size >= 1000 && unit < 3) {
        size /= 1000;
        unit += 1;
    }
    const int digits = unit == 0 || size >= 100 ? 0 : size >= 10 ? 1 : 2;
    return toFixedJs(size, digits) + QLatin1Char(' ') + QLatin1String(units[unit]);
}

std::optional<int> transferPercent(const std::optional<DownloadTransfer> &transfer)
{
    if (!transfer || transfer->total <= 0)
        return std::nullopt;
    return int(std::min(100.0, std::floor(transfer->loaded / transfer->total * 100)));
}

QString transferDetail(const DownloadTransfer &transfer)
{
    const QString sizes =
        QStringLiteral("%1 of %2").arg(formatBytes(transfer.loaded), formatBytes(transfer.total));
    return transfer.bytesPerSecond > 0
               ? sizes + QStringLiteral(" · ") + formatBytes(transfer.bytesPerSecond) +
                     QStringLiteral("/s")
               : sizes;
}

QString importTitle(const ImportTask &task)
{
    if (task.source == QLatin1String("gelbooru-favorites"))
        return QStringLiteral("Gelbooru favorites");
    return task.operation == QLatin1String("remove")
               ? QStringLiteral("Remove from %1").arg(task.destinationName)
               : QStringLiteral("Add to %1").arg(task.destinationName);
}

double importVisited(const ImportTask &task)
{
    return task.examined.value_or(task.addedCount);
}

std::optional<int> importProgress(const ImportTask &task)
{
    if (!task.total)
        return std::nullopt;
    if (*task.total <= 0)
        return 100;
    // Math.round: ties go up.
    return int(std::min(100.0, std::floor(importVisited(task) / *task.total * 100 + 0.5)));
}

QString importCount(const ImportTask &task)
{
    const QString label = task.addedCount == 1 ? QStringLiteral("post") : QStringLiteral("posts");
    return QStringLiteral("%1 %2 %3").arg(formatCount(task.addedCount), label, orderedNoun(task));
}

QString importDetail(const ImportTask &task)
{
    const ImportDetailParts parts = importDetailParts(task);
    return parts.end.isEmpty() ? parts.text : parts.text + QStringLiteral(" · ") + parts.end;
}

ImportDetailParts importDetailParts(const ImportTask &task)
{
    const QString noun = orderedNoun(task);
    const bool unfinished = task.state != QLatin1String("succeeded");
    if (unfinished && task.stage == QLatin1String("listing")) {
        return {task.total
                    ? QStringLiteral("Listing about %1 favorites…").arg(formatCount(*task.total))
                    : QStringLiteral("Listing favorites…"),
                {}};
    }
    if (unfinished && task.stage == QLatin1String("details") && task.total) {
        return {QStringLiteral("%1 of %2 details fetched")
                    .arg(formatCount(importVisited(task)), formatCount(*task.total)),
                {}};
    }
    if (unfinished && task.stage == QLatin1String("saving"))
        return {QStringLiteral("Saving favorites"),
                QStringLiteral("%1 %2").arg(formatCount(task.addedCount), noun)};
    if (!task.total)
        return {importCount(task), {}};
    if (!task.examined) {
        return {QStringLiteral("%1 of %2 %3")
                    .arg(formatCount(task.addedCount), formatCount(*task.total), noun),
                {}};
    }
    return {QStringLiteral("%1 of %2 checked")
                .arg(formatCount(*task.examined), formatCount(*task.total)),
            QStringLiteral("%1 %2").arg(formatCount(task.addedCount), noun)};
}

QString importShort(const ImportTask &task)
{
    if (!task.total)
        return importCount(task);
    return QStringLiteral("%1 / %2").arg(formatCount(importVisited(task)),
                                         formatCount(*task.total));
}

QString importState(const ImportTask &task)
{
    if (task.state == QLatin1String("failed"))
        return QStringLiteral("Failed");
    if (task.state == QLatin1String("paused"))
        return QStringLiteral("Paused");
    if (task.state == QLatin1String("queued"))
        return QStringLiteral("Queued");
    if (task.state == QLatin1String("leased")) {
        const auto progress = importProgress(task);
        return progress ? QStringLiteral("%1%").arg(*progress) : QStringLiteral("Running");
    }
    return QStringLiteral("Completed");
}

QString importFailure(const QString &error)
{
    if (error == QLatin1String("source auth required"))
        return QStringLiteral("Gelbooru rejected the request. Check the API key.");
    if (error == QLatin1String("album was not found"))
        return QStringLiteral("The album is no longer available.");
    return QStringLiteral("The import stopped with an error.");
}

QString downloadFailure(const QString &error)
{
    if (error == QLatin1String("unavailable"))
        return QStringLiteral("This file is unavailable.");
    if (error == QLatin1String("verification failed"))
        return QStringLiteral("The download could not be verified.");
    return QStringLiteral("The download failed.");
}

} // namespace panbooru::core
