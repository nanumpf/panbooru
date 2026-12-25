#pragma once

#include <QJsonValue>
#include <QList>
#include <QSet>
#include <QString>
#include <optional>

namespace panbooru::core
{

/// Port of `tasks.ts`: the client view of the task snapshot (`JobService::list`) plus all display strings.
/// Fetching and polling belong to the shell's task controller; this file is pure.

struct DownloadJob {
    QString id;
    QString state;
    double progress = 0;
    QString error; ///< empty = none
    QString itemId;
};

struct ImportTask {
    QString id;
    QString state;
    QString operation = QStringLiteral("add"); ///< "add" | "remove"
    QString source = QStringLiteral("query");  ///< "gelbooru-favorites" | "query"
    QString destinationName;
    double addedCount = 0;
    std::optional<double> examined;
    std::optional<double> total;
    QString stage; ///< "listing" | "details" | "saving" | empty
    QString error; ///< empty = none
};

/// Bytes received and recent rate across the current batch of original downloads.
struct DownloadTransfer {
    double loaded = 0;
    double total = 0;
    double bytesPerSecond = 0;
};

struct TaskSnapshot {
    QList<DownloadJob> jobs;
    std::optional<DownloadTransfer> transfer;
    QList<ImportTask> imports;
};

DownloadJob downloadJobFromJson(const QJsonValue &value);
ImportTask importTaskFromJson(const QJsonValue &value);
/// `data` of the jobs response (`{jobs, transfer, imports}`); missing parts become empty.
TaskSnapshot taskSnapshotFromJson(const QJsonValue &data);

bool jobActive(const DownloadJob &job);
bool importActive(const ImportTask &task);
bool importRunning(const ImportTask &task);

QString formatBytes(double value);
/// Whole percent, or nothing when the total is unknown.
std::optional<int> transferPercent(const std::optional<DownloadTransfer> &transfer);
QString transferDetail(const DownloadTransfer &transfer);

QString importTitle(const ImportTask &task);
double importVisited(const ImportTask &task);
std::optional<int> importProgress(const ImportTask &task);
QString importCount(const ImportTask &task);
QString importDetail(const ImportTask &task);
/// `importDetail` in two parts for layouts with a left and a right slot ("120 of 900 checked",
/// "80 added"); `end` is empty when the detail has one part. Not ported: the UI never shows the
/// joined form's separator.
struct ImportDetailParts {
    QString text;
    QString end;
};
ImportDetailParts importDetailParts(const ImportTask &task);
QString importShort(const ImportTask &task);
QString importState(const ImportTask &task);
QString importFailure(const QString &error);
QString downloadFailure(const QString &error);
/// A failed-originals card (one per downloadFailure text) shows this many of its posts, the first.
constexpr int kFailedGroupPosts = 6;

/// Imports the owner cancelled from this client. When one leaves the task list it ended because
/// of that cancel, so the sidebar does not announce it as completed.
class StoppedImports
{
public:
    void add(const QString &id) { m_ids.insert(id); }
    bool contains(const QString &id) const { return m_ids.contains(id); }
    bool take(const QString &id) { return m_ids.remove(id); }

private:
    QSet<QString> m_ids;
};

} // namespace panbooru::core
