#pragma once

#include "backend/backend.h"

#include <QJsonObject>
#include <QStringList>
#include <functional>

namespace panbooru::backend
{

struct ExportOutcome {
    bool ok = false;
    int status = 200;
    QString code;
    QString message;
    QString path;          ///< The written archive (backend/app only, never QML).
    int included = 0;
    QStringList omitted;   ///< Names of items that had no stored original.
    qint64 bytes = 0;
};

/// Bulk export of stored originals as a ZIP (`POST /api/library/exports`).
///
/// Body: `{itemIds: [...]}` (ids may also be remote post ids), optionally `archive: true`.
/// Default layout (legacy parity): originals at the archive root under their upstream file
/// names, de-duplicated with `-2`, `-3`. With `archive: true` the layout is the importable
/// `panbooru-archive-1`: `manifest.json` plus `files/<sha256>`.
/// Query descriptors are accepted only for `source: favorites|album` without a search query
/// (all members minus `excludedIds`); anything needing search answers 501 until the search
/// service exists. Limits: 500 files, 2 GiB of originals (413 `ZIP_TOO_LARGE`).
/// Safe mode (docs/SAFE-MODE-PLAN.md), read from `Backend::safeMode()` when `run` is called: the
/// selection is resolved right then to items rated General only (explicit ids that are not are
/// dropped silently), an album not marked "Show in safe mode" answers 404, and an archive
/// manifest lists visible albums only.
class ExportService : public Service
{
    Q_OBJECT
public:
    static constexpr int kMaxFiles = 500;
    static constexpr qint64 kMaxBytes = 2LL * 1024 * 1024 * 1024;

    explicit ExportService(Backend &backend);
    void registerRoutes(Router &router) override;

    /// Writes the archive to `destination` (via a `.part` file, renamed on success). `progress`
    /// runs on `context`'s thread with (bytes written, total bytes); `done` once. `shouldCancel`
    /// may be called from a worker thread.
    void run(const QJsonObject &body, const QString &destination, QObject *context,
             std::function<void(qint64, qint64)> progress,
             std::function<void(const ExportOutcome &)> done,
             std::function<bool()> shouldCancel = {});

    /// Default folder for exports started through the route.
    static QString defaultDirectory();
};

} // namespace panbooru::backend
