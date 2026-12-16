#pragma once

#include "backend/backend.h"

#include <QJsonObject>
#include <QStringList>
#include <QThreadPool>
#include <atomic>
#include <functional>

namespace panbooru::backend
{

struct ExportOutcome {
    bool ok = false;
    QString code; ///< BAD_REQUEST, NOT_FOUND, NOT_IMPLEMENTED, PAYLOAD_TOO_LARGE, CANCELLED, EXPORT_FAILED

    QString message;
    QString path;          ///< The written archive (backend/app only, never QML).
    int included = 0;
    QStringList omitted;   ///< Names of items that had no stored original.
    qint64 bytes = 0;
};

/// Bulk export of stored originals as a ZIP.
///
/// Selection: `{itemIds: [...]}` (ids may also be remote post ids), optionally `archive: true`.
/// Default layout (legacy parity): originals at the archive root under their upstream file
/// names, de-duplicated with `-2`, `-3`. With `archive: true` the layout is the importable
/// `panbooru-archive-1`: `manifest.json` plus `files/<sha256>`.
/// Query descriptors (a whole-query selection) are accepted for `source: favorites|album`: the
/// local search of that view (query, rating, media, sort, posted dates) minus `excludedIds`. A
/// Gelbooru search descriptor answers NOT_IMPLEMENTED. Limits: 500 files, 2 GiB of originals
/// (PAYLOAD_TOO_LARGE).
/// Safe mode (docs/SAFE-MODE-PLAN.md), read from `Backend::safeMode()` when `run` is called: the
/// selection is resolved right then to items rated General only (explicit ids that are not are
/// dropped silently), an album not marked "Show in safe mode" answers NOT_FOUND, and an archive
/// manifest lists visible albums only.
class ExportService : public Service
{
    Q_OBJECT
public:
    static constexpr int kMaxFiles = 500;
    static constexpr qint64 kMaxBytes = 2LL * 1024 * 1024 * 1024;

    explicit ExportService(Backend &backend);
    ~ExportService() override;
    /// Cancels a running export and waits for its worker.
    void stop() override;

    /// Writes the archive into `defaultDirectory()` (`panbooru.zip`, `panbooru (1).zip`, ...) and
    /// replies `{name, included, omitted: [names], bytes}`. The app's downloads use `run`.
    void exportItems(const QJsonObject &selection, Reply reply);

    /// Writes the archive to `destination` (via a `.part` file, renamed on success). `progress`
    /// runs on this service's thread with (bytes written, total bytes); `done` once. Neither runs
    /// once `context` (which must live on this service's thread) is destroyed. `shouldCancel`
    /// may be called from a worker thread.
    void run(const QJsonObject &body, const QString &destination, QObject *context,
             std::function<void(qint64, qint64)> progress,
             std::function<void(const ExportOutcome &)> done,
             std::function<bool()> shouldCancel = {});

    /// Default folder for `exportItems`.
    static QString defaultDirectory();

private:
    std::atomic<bool> m_cancel{false};
    QThreadPool m_pool; ///< the zip workers; stop() waits for them
};

} // namespace panbooru::backend
