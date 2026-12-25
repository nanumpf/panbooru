#pragma once

#include "core/downloadmanifest.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <optional>

/// Persistence half of search downloads (docs/features/search-downloads.md): the
/// `search_downloads` rows and their `search_download_files`. Everything here runs on the DbThread
/// connection; `SearchDownloadService` drives it.
namespace panbooru::backend::downloads
{

struct DownloadRow {
    QString id;
    QString name;
    QString folder; ///< Absolute; backend and app only, never QML.
    QString tags;   ///< The frozen upstream query (safe-mode rewrite, blacklist, media).
    QString state;  ///< queued | running | paused | failed | done
    QString phase;  ///< walk | skipped
    QString error;
    QJsonObject search;  ///< {source, booru?, query, rating, media, postedFrom, postedTo}
    /// {template, sidecars, limit, videos, embed, check?}; `check` (another booru only):
    /// `{ratings, excluded}`, what each reply is checked against (boorusearch::BooruSearch).
    QJsonObject options;
    QSet<QString> excluded;
    std::optional<qint64> fromId;
    std::optional<qint64> toId;
    std::optional<qint64> cursor; ///< Lowest id of the last finished batch.
    std::optional<qint64> total;
    bool safe = false;

    int limit() const;           ///< 0 = all
    bool videos() const;
    QString templateText() const;
    QStringList sidecarKinds() const;
    bool embed() const; ///< Embed tags into JPEG and PNG files (off for rows from before it).
    /// The booru the download walks: `search.booru`, "gelbooru" when absent (rows from before
    /// boorus).
    QString booru() const;
};

struct NewDownload {
    QString name;
    QString folder;
    QString tags;
    QJsonObject search;
    QJsonObject options;
    QStringList excludedIds;
    std::optional<qint64> fromId;
    std::optional<qint64> toId;
    bool safe = false;
};

QString insertDownload(QSqlDatabase &db, const NewDownload &d, qint64 now);
std::optional<DownloadRow> readDownload(QSqlDatabase &db, const QString &id);
/// Startup recovery: rows a crash left `running` go back to `queued`. Returns how many.
int recoverRunning(QSqlDatabase &db);
/// The oldest `queued` row not in `skip`, now `running`.
std::optional<DownloadRow> claimNextDownload(QSqlDatabase &db, qint64 now, const QSet<QString> &skip = {});
/// Whether a `queued` row not in `skip` is left (after a claim: it could not be stored).
bool hasQueued(QSqlDatabase &db, const QSet<QString> &skip);
bool isRunning(QSqlDatabase &db, const QString &id);

/// A `written` or `skipped` file row exists for the post.
bool isRecorded(QSqlDatabase &db, const QString &downloadId, qint64 postId);
/// Case-folded names of the files this download wrote.
QSet<QString> recordedNames(QSqlDatabase &db, const QString &downloadId);
/// Both false when the row could not be stored (a full disk).
bool recordWritten(QSqlDatabase &db, const QString &downloadId, const core::DownloadedPost &post, qint64 now);
bool recordSkipped(QSqlDatabase &db, const QString &downloadId, qint64 postId, const QJsonObject &post,
                   const QString &error, qint64 now);

/// Records a finished batch while the row is `running`; `done` makes it `done`. False otherwise.
bool commitBatch(QSqlDatabase &db, const QString &downloadId, qint64 cursor, std::optional<qint64> total,
                 bool done, qint64 now);
/// Moves the row from one of the `|`-separated states in `from` to `to`, storing `error` (empty
/// clears it). False when the row was in none of them.
bool setState(QSqlDatabase &db, const QString &id, const QString &from, const QString &to,
              const QString &error, qint64 now);
/// `skipped` files become `retry`, the row `queued` in phase `skipped`. Returns how many,
/// -1 when it could not be stored (nothing has changed then).
int queueSkipped(QSqlDatabase &db, const QString &id, qint64 now);
/// The walk ended: a `running` row's `skipped` files become `retry` and the row stays `running`
/// in phase `skipped`. Returns how many (0 changes nothing), -1 when it could not be stored: call it
/// in a transaction.
int beginRetryPass(QSqlDatabase &db, const QString &id, qint64 now);
QList<qint64> retryPostIds(QSqlDatabase &db, const QString &id, int limit);
/// Ends the `skipped` phase: the row goes back to phase `walk`.
void endSkippedPhase(QSqlDatabase &db, const QString &id, qint64 now);
/// False when it could not be stored: the row is still there.
bool deleteDownload(QSqlDatabase &db, const QString &id);

/// `{id, name, folderName, state, phase, error, written, skipped, total, bytes}`. Never the path.
QJsonObject downloadView(QSqlDatabase &db, const DownloadRow &row);
/// Every row's view, newest first; with `safe` only rows queued in a safe workspace.
QJsonArray listDownloads(QSqlDatabase &db, bool safe);
/// The manifest of the files this download wrote.
core::DownloadManifest manifestFor(QSqlDatabase &db, const DownloadRow &row);

} // namespace panbooru::backend::downloads
