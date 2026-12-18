#pragma once

#include "backend/source/gelboorunormalize.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include <optional>

namespace panbooru::backend
{

class Backend;
class GelbooruClient;

/// Safe-mode judging of one booru's tags
/// (docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md), asked through
/// `client`. A tag's General count is the post count of `<tag> rating:general`; it is stored in
/// `tag_safety` under the client's booru id and reused while core::isTagCheckFresh holds. Lives on
/// the GUI thread with its SourceService; all SQL runs on the DB thread.
class TagSafety : public QObject
{
    Q_OBJECT
public:
    TagSafety(Backend &backend, GelbooruClient &client, QObject *parent = nullptr);

    /// Safe-mode filter for suggestions: keeps the tags core::isTagShownInSafeMode accepts, in
    /// input order, with `count` replaced by the General count. Calls `done` on this object's
    /// thread once every check is back or after the check timeout (1.5 s); tags without a result
    /// by then, failed checks and names that aren't literal search tags are left out. `done` is
    /// skipped when `context` is gone.
    void filter(const QList<gelbooru::Tag> &tags, QObject *context,
                std::function<void(QList<gelbooru::Tag>)> done);
    /// One check of `name`, which currently has `total` posts: the stored General count when fresh,
    /// otherwise fetched and stored. `done(general)`; `general` < 0 means the check failed, 0 for a
    /// name that isn't a literal search tag (nothing is sent or stored for it).
    void check(const QString &name, qint64 total, QObject *context,
               std::function<void(qint64 general)> done);

    /// Background walk over Gelbooru's most-used tags (up to 200 pages of 100, by count), checking
    /// each tag without a fresh stored check, one request per tick. A tick is skipped without
    /// complete credentials, while Gelbooru is switched off, while the fetcher reports API rate
    /// limiting, or within 2 s of any user request to Gelbooru
    /// (GelbooruClient::lastForegroundRequestMs). Progress is stored in `tag_safety_warmup` after
    /// each page; once the walk has finished it never runs again. SourceService turns it on at startup: it runs while the
    /// app is running, whatever the workspace's safe mode is.
    /// Gelbooru's only: for another booru this does nothing.
    void setWarmupEnabled(bool on);
    bool warmupDone() const { return m_done; }
    /// The warm-up as a background task, for the task bar: `checked` of `total` tags walked.
    struct WarmupProgress {
        int checked = 0;
        int total = 0;
    };
    /// Set while the warm-up is on, has read its stored progress, is not done, and Gelbooru is
    /// switched on with complete credentials (it can't move otherwise). Changes are announced by
    /// `warmupProgressChanged`: at once when it starts, stops or finishes, otherwise at most every
    /// 5 s.
    std::optional<WarmupProgress> warmupProgress() const;
    /// Defaults: 10000 ms before the first tick, 1000 ms between ticks, 200 pages. A start
    /// already scheduled with the old delay begins at the new one.
    void setWarmupTimingForTesting(int initialDelayMs, int intervalMs, int maxPages);

    void setCheckTimeoutForTesting(int ms) { m_timeoutMs = ms; }

signals:
    void warmupProgressChanged();

private:
    struct Stored {
        qint64 general = 0;
        qint64 total = 0;
        qint64 checkedAt = 0;
    };
    /// Stored rows for `names`, read on the DB thread, delivered on this object's thread.
    void readStored(const QStringList &names, std::function<void(QHash<QString, Stored>)> done);
    /// Asks Gelbooru (one request per name however many callers wait) and stores a success. At
    /// most 4 checks are out at once; the rest wait, newest first, so the latest keystroke goes
    /// ahead of stale ones. `background` checks (the warm-up) don't count as user requests.
    void fetch(const QString &name, qint64 total, std::function<void(qint64)> done,
               bool background = false);
    void sendCheck(const QString &name, qint64 total, bool background);

    void scheduleStart();
    bool canAsk() const; ///< Gelbooru is switched on and its credentials are complete
    void tick();
    void fetchPage();
    void saveProgress();
    /// Emits warmupProgressChanged when shown-or-not changed, or (with `throttled`) when the count
    /// changed and the last emit is 5 s old.
    void announceProgress(bool throttled);

    Backend &m_backend;
    GelbooruClient &m_client;
    QString m_source; ///< the client's booru id, for the SQL
    QHash<QString, QList<std::function<void(qint64)>>> m_waiting;
    struct QueuedCheck {
        QString name;
        qint64 total = 0;
        bool background = false;
    };
    QList<QueuedCheck> m_checkQueue; ///< newest first
    int m_inFlight = 0;
    int m_timeoutMs = 1500;

    // Warm-up
    QTimer m_timer;
    bool m_enabled = false;
    int m_generation = 0; ///< bumped on every enable/disable, so a stale start does nothing
    int m_initialDelayMs = 10000;
    int m_maxPages = 200;
    bool m_loaded = false; ///< progress read from the database
    bool m_busy = false;   ///< a read or request of the warm-up is out
    bool m_done = false;
    int m_nextPage = 0;
    bool m_lastPage = false; ///< the queued tags are from the last page
    QList<gelbooru::Tag> m_queue;
    bool m_announcedShown = false;
    int m_announcedChecked = -1;
    QElapsedTimer m_lastAnnounce;
};

} // namespace panbooru::backend
