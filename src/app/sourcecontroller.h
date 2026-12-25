#pragma once

#include "backend/library/albumservice.h"
#include "backend/source/sourceservice.h"
#include "backendaccess.h"
#include "core/postkey.h"

#include <QJSValue>
#include <QJsonObject>
#include <QObject>
#include <QQmlEngine>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <optional>

/// Typed face of the source routes (search, autocomplete, date bounds, tags, post by key,
/// rate-limit status) plus the saved-search probe the explore page needs for its bookmark button.
/// Singleton `SourceController`. Everything is asynchronous; nothing blocks the GUI thread.
///
/// The calls a view makes take its booru (core::PostKey::booru) as a trailing argument; without
/// it they ask Gelbooru. A booru that can't be asked answers BOORU_UNAVAILABLE, a query it can't
/// run BOORU_UNSUPPORTED (SourceService); neither is retried.
///
/// Requests return an integer token and answer with a signal carrying that token. A caller that
/// started a newer request ignores replies whose token is older, or calls `cancel(token)` which
/// guarantees the signal for that token is never emitted. `suggest` and `matchSaved` supersede
/// themselves: only the latest call ever answers.
///
///   search(query, page, ratings, booru) -> token; searchFinished(token, ok, posts, total, message,
///                                          code, fetched)
///       `ratings`: array of rating names ("General", ...) to restrict to, or undefined for all.
///       Transient failures (Gelbooru unreachable or unreadable) are retried twice (600 ms, 1500 ms) before
///       `ok` is false. Posts are the backend post objects (id, tags, width, height, rating, ...).
///       `code` is the backend's error code ("" when ok). `fetched`: the posts the booru's page
///       held before the local reply check dropped any (another booru); -1 when it does not say.
///       `extra`: `dropped`, the md5s of the posts that check dropped; with RATE_LIMITED
///       `retryAfterMs`, how long the booru is not asked again.
///   searchMatched(query, page, ratings, blacklist, booru, matched) -> token; searchFinished
///       `search` with the query's tags matched for the booru (SourceService::searchMatchedOn).
///       `extra` gains `tagsUsed` ({typed: used}, "" for a tag left out) and `matched`, to pass
///       back for the other pages of the same result; with BOORU_MISSING_TAG it holds `tagsUsed`
///       and `missing`.
///   setTagMatch(booru, name, match)     -> token; tagMatchSaved(token, ok)
///       Stores the user's correction: `match` is `booru`'s tag for `name` in later matched
///       searches, "" removes it (TagMatcher::setUserMatch). Not `ok`: refused or not stored.
///   learnFromCopies(reference, others)
///       One file on several boorus, each copy as {booru, md5, tags}; `reference` is the default
///       booru's. Teaches the other boorus' tag names (TagMatcher::learn); no answer, no request.
///   countPosts(query, ratings, booru)   -> token; countFinished(token, ok, total)
///       Gelbooru's total for the search without any blacklist terms (one post fetched, no
///       retries). Explore compares it with its page's total ("Blacklist on, 312 hidden").
///   suggest(value, booru)               -> token; suggestionsReady(token, suggestions)
///       Completes the last whitespace-separated token of `value` (leading "-" ignored, at least 2
///       characters, otherwise an empty list is emitted at once). Suggestions: {name, category, count}.
///   dateBounds(from, to, booru)         -> token; dateBoundsFinished(token, ok, bounds, code)
///       `bounds` holds `fromId` / `toId` (numbers) when resolved, `retryAfterMs` with RATE_LIMITED.
///   lookupTags(names, booru)            -> token; tagsFinished(token, ok, tags)
///       ({name, category, count})
///   tagCategories(names, callback, booru) callback({ok, code, categories: {name: category}, tags,
///                                       unanswered: [name], data: {tags}}) on the GUI thread;
///                                       returns the token. `unanswered`: names whose request
///                                       failed. Don't remember those as unknown: ask again.
///   post(id)                            -> token; postFinished(token, ok, code, post)
///   cancel(token)
///
/// Rate limit: `rateLimited`, `retryAfterMs`, `consecutiveFailures` mirror GET
/// SourceService::status; `refreshStatus()` re-reads it (also done after failed searches) and
/// while limited it is polled every second. `rateLimitChanged` fires on any change.
///
/// Saved-search probe of the applied query (the Library controllers own the full CRUD):
///   matchSaved(payload) -> token; savedMatchFinished(token, ok, matched, id, bookmarkLabel)
///   saveSearch(payload) -> saveSearchFinished(ok, code, conflict, id, bookmarkLabel); on a
///       conflict `id` is the search already saved
///   deleteSavedSearch(id) -> deleteSavedFinished(id, ok)
class SourceController : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_NAMED_ELEMENT(SourceController)
    QML_SINGLETON
    Q_PROPERTY(bool rateLimited READ rateLimited NOTIFY rateLimitChanged)
    Q_PROPERTY(int retryAfterMs READ retryAfterMs NOTIFY rateLimitChanged)
    Q_PROPERTY(int consecutiveFailures READ consecutiveFailures NOTIFY rateLimitChanged)

public:
    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit SourceController(QObject *parent);
    explicit SourceController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    /// The engine's backend (AppContext).
    static SourceController *create(QQmlEngine *engine, QJSEngine *);

    bool rateLimited() const { return m_limited; }
    int retryAfterMs() const { return m_retryAfterMs; }
    int consecutiveFailures() const { return m_failures; }

    Q_INVOKABLE int search(const QString &query, int page, const QVariant &ratings = QVariant(),
                           const QString &booru = panbooru::core::kGelbooru);
    /// The search with a fixed tag blacklist (Explore passes its view's list, empty for a view
    /// searched without it). `search` above sends the current list
    /// (docs/features/tag-blacklist.md).
    int search(const QString &query, int page, const QVariant &ratings,
               const panbooru::core::BlacklistList &blacklist,
               const QString &booru = panbooru::core::kGelbooru);
    Q_INVOKABLE int searchMatched(const QString &query, int page, const QVariant &ratings,
                                  const panbooru::core::BlacklistList &blacklist,
                                  const QString &booru, const QVariantMap &matched = {});
    Q_INVOKABLE int setTagMatch(const QString &booru, const QString &name, const QString &match);
    Q_INVOKABLE void learnFromCopies(const QVariantMap &reference, const QVariantList &others);
    int countPosts(const QString &query, const QVariant &ratings = QVariant(),
                   const QString &booru = panbooru::core::kGelbooru);
    Q_INVOKABLE int suggest(const QString &value,
                            const QString &booru = panbooru::core::kGelbooru);
    Q_INVOKABLE int dateBounds(const QString &from, const QString &to,
                               const QString &booru = panbooru::core::kGelbooru);
    Q_INVOKABLE int lookupTags(const QStringList &names,
                               const QString &booru = panbooru::core::kGelbooru);
    Q_INVOKABLE int tagCategories(const QStringList &names, const QJSValue &callback,
                                  const QString &booru = panbooru::core::kGelbooru);
    Q_INVOKABLE int post(const QString &id);
    Q_INVOKABLE void cancel(int token);
    Q_INVOKABLE void refreshStatus();

    Q_INVOKABLE int matchSaved(const QVariantMap &payload);
    Q_INVOKABLE void saveSearch(const QVariantMap &payload);
    Q_INVOKABLE void deleteSavedSearch(const QString &id);

signals:
    void searchFinished(int token, bool ok, const QVariantList &posts, double total,
                        const QString &message, const QString &code, int fetched,
                        const QVariantMap &extra);
    void tagMatchSaved(int token, bool ok);
    void countFinished(int token, bool ok, double total);
    void suggestionsReady(int token, const QVariantList &suggestions);
    void dateBoundsFinished(int token, bool ok, const QVariantMap &bounds, const QString &code);
    void tagsFinished(int token, bool ok, const QVariantList &tags);
    void postFinished(int token, bool ok, const QString &code, const QVariantMap &post);
    void rateLimitChanged();
    void savedMatchFinished(int token, bool ok, bool matched, const QString &id,
                            const QString &bookmarkLabel);
    void saveSearchFinished(bool ok, const QString &code, bool conflict, const QString &id,
                            const QString &bookmarkLabel);
    void deleteSavedFinished(const QString &id, bool ok);

protected:
    void backendChanged() override;

private:
    int begin();
    bool finish(int token) { return m_active.remove(token); }
    struct SearchArgs {
        QString booru;
        QString query;
        QStringList ratings;
        qint64 page = 0;
        std::optional<panbooru::core::BlacklistList> blacklist;
        bool matchTags = false; ///< `searchMatched`
        QJsonObject matched;
    };
    void sendSearch(int token, const SearchArgs &args, int attempt);
    static bool isTransient(const panbooru::backend::Result &r);
    panbooru::backend::SourceService *source() const
    {
        return service<panbooru::backend::SourceService>();
    }
    panbooru::backend::AlbumService *albums() const
    {
        return service<panbooru::backend::AlbumService>();
    }
    void applyStatus(bool limited, int retryAfterMs, int failures);

    int m_nextToken = 0;
    QSet<int> m_active;
    int m_suggestToken = 0;
    int m_matchToken = 0;
    bool m_limited = false;
    int m_retryAfterMs = 0;
    int m_failures = 0;
    bool m_statusInFlight = false;
    QTimer m_statusTimer;
};
