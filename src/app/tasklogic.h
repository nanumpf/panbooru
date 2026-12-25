#pragma once

#include <QHash>
#include <QObject>
#include <QQmlEngine>
#include <QSet>
#include <QVariantMap>

#include "core/libraryrefresh.h"
#include "core/tasks.h"

/// Display model for the task bar, computed from `JobService::list` with the core tasks port.
/// An instance keeps the state the web sidebar kept (previous snapshot, imports cancelled here,
/// job-change tracker). QML does the polling and the timers.
///
/// `update(data)` returns:
///   reload: bool        work that was already running changed (emit `libraryChanged`)
///   active, failed: bool; completed: bool (something just finished)
///   finished: [import view]   imports that just left the list (not cancelled here)
///   imports: [import view]; downloads: {count, title, percent (-1 unknown), detail, sizes
///     ("x of y" files), bytes ("12.0 MB of 48.0 MB" while one file downloads, else ""), jobId}
///   searchDownloads: [{id, title, name, folderName, state, tone ("running"|"paused"|"failed"|"done"),
///     percent (-1 unknown), stateText ("42%", "Paused", "Queued", ...), detail ("140 of 1,204"),
///     detailEnd (bytes), failure, written, skipped,
///     actions (ids: pause resume cancel retry dismiss show retry-skipped)}]
///   finishedDownloads: [{id, name, written}]  downloads that turned done since the last update
///   tagCheck: {title, stateText ("42%"), percent, detail ("4,300 of 20,000 tags")} while the
///     safe-mode tag check (TagSafety's warm-up) runs, else empty. It counts as a running task
///     (caption, meter, summary, `active`) without actions; its end counts as `completed`.
///   failedGroups: failed original downloads by message, in order of first appearance:
///     [{key, message, title ("Original of post 123" | "3 originals"), count, ids,
///       posts: [{jobId, itemId, postId ("" unless Gelbooru), blacklisted}] (max 6),
///       extra (count - posts)}]
///   failedJobIds: every failed original's job id
///   summary: "2 running, 1 paused, 1 failed" ("Background tasks" when nothing counts)
///   caption, captionEnd, captionFailed (the bar's left, right and failure slots; "" when
///     empty), captionEndIsProgress (captionEnd is a count or percent the meter also shows, so
///     the bar may drop it to fit the caption), percent (-1 = indeterminate), indeterminate,
///     pausable, resumable, failureCount
/// import view: {id, state, title, stateText, percent (-1), now, max, detail, detailEnd, failure,
///   failedCount, tone ("running"|"paused"|"failed"), source, operation ("add"|"remove"),
///   destinationKind ("album"|"favorite"), albumId (album destinations)}
///
/// The bar's caption uses the same title and state text as the card of a lone task.
class TaskLogic : public QObject
{
    Q_OBJECT
    QML_ELEMENT
public:
    explicit TaskLogic(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QVariantMap update(const QVariant &data);
    Q_INVOKABLE QVariantMap importView(const QVariant &importJson) const;
    /// Remember that the owner cancelled this import so its disappearance is not "completed".
    Q_INVOKABLE void noteCancelled(const QString &id) { m_stopped.add(id); }
    Q_INVOKABLE void noteJobCancelled() { m_suppress = true; }
    Q_INVOKABLE void reset();

private:
    /// `raw` is the import's JSON: fields the core ImportTask does not carry.
    QVariantMap view(const panbooru::core::ImportTask &task, const QVariantMap &raw) const;

    panbooru::core::TaskSnapshot m_last;
    QHash<QString, QVariantMap> m_lastRaw; ///< Import id -> JSON of `m_last`'s imports.
    /// Search downloads seen done (and not in another state since). Kept when a row leaves the
    /// snapshot, as a safe workspace hides non-safe ones, so its return is not news.
    QSet<QString> m_doneDownloads;
    bool m_downloadsSeen = false;
    bool m_tagCheckSeen = false; ///< the last snapshot had the tag check running
    panbooru::core::JobChangeTracker m_tracker;
    panbooru::core::StoppedImports m_stopped;
    bool m_suppress = false;
    bool m_sawActivity = false;
};
