#pragma once

#include "backendaccess.h"

namespace panbooru::backend
{
class AlbumService;
}

#include <QHash>
#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <deque>
#include <memory>

#include "libraryutil.h"

/// Rows of the saved-search list; roles mirror `AlbumService::listSavedSearches`.
class SavedSearchesModel : public panbooru::app::library::VariantMapListModel
{
    Q_OBJECT
    QML_ANONYMOUS
public:
    explicit SavedSearchesModel(QObject *parent = nullptr);
};

/// Saved searches. Singleton `SavedSearchesController`.
///
///   savedSearches / model     the saved searches (kept fresh from `Backend::changed("saved")`)
///   contentChanged()          debounced; pages showing saved searches reload from it
///
/// Operations take an optional JS callback `{ok, data, code, message}` and have a C++
/// overload taking a `Done`.
class SavedSearchesController : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_NAMED_ELEMENT(SavedSearchesController)
    QML_SINGLETON
    Q_PROPERTY(QVariantList savedSearches READ savedSearches NOTIFY savedSearchesChanged)
    Q_PROPERTY(SavedSearchesModel *model READ model CONSTANT)

public:
    using Done = panbooru::app::library::Done;

    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit SavedSearchesController(QObject *parent);
    explicit SavedSearchesController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    /// The engine's backend (AppContext).
    static SavedSearchesController *create(QQmlEngine *engine, QJSEngine *);

    QVariantList savedSearches() const { return m_searches; }
    SavedSearchesModel *model() const { return m_model; }

    Q_INVOKABLE void refresh(const QJSValue &callback = QJSValue());
    void refresh(Done done);

    /// `body` is an applied search plus `{type, name}`: {query, rating[], media[], sort, postedFrom,
    /// postedTo, booru, multi, leftOut[], ...} (no booru: Gelbooru; no multi: off). Code CONFLICT means the same search is already
    /// saved (`matchId` names it). Its cover is filled in right away (`loadCover`).
    Q_INVOKABLE void createSaved(const QVariantMap &body, const QJSValue &callback = QJSValue());
    void createSaved(const QVariantMap &body, Done done);
    /// The search of a `Workspace` view map as `createSaved` takes it: its query, applied filters
    /// and order, posted days, booru and Multi-Booru state.
    Q_INVOKABLE QVariantMap viewBody(const QVariantMap &view) const;
    /// `body`: {name, type}.
    Q_INVOKABLE void update(const QString &id, const QVariantMap &body,
                            const QJSValue &callback = QJSValue());
    void update(const QString &id, const QVariantMap &body, Done done);
    Q_INVOKABLE void remove(const QString &id, const QJSValue &callback = QJSValue());
    void remove(const QString &id, Done done);
    /// `data.exploration` describes the view to open in Explore.
    Q_INVOKABLE void open(const QString &id, const QJSValue &callback = QJSValue());
    void open(const QString &id, Done done);
    /// `picks`: what `loadPreview` gave; the pictures of the chosen ones are stored with the cover.
    Q_INVOKABLE void setCover(const QString &id, const QVariantList &coverIds,
                              const QVariantList &picks, const QJSValue &callback = QJSValue());
    void setCover(const QString &id, const QVariantList &coverIds, const QVariantList &picks,
                  Done done);
    /// The saved search equal to an applied search, if any (`data` is that search or null).
    Q_INVOKABLE void match(const QVariantMap &appliedSearch, const QJSValue &callback = QJSValue());
    void match(const QVariantMap &appliedSearch, Done done);

    /// Page data of the saved page: `data` is `{savedSearches}`.
    Q_INVOKABLE void loadPage(const QJSValue &callback = QJSValue());
    void loadPage(Done done);

    /// For a search (a row of `savedSearches`) without a stored cover: samples its first results
    /// (`loadPreview`), answers with them once, and stores the first four with the search. That
    /// cover never changes by itself, only through `setCover`, so the page shows it from disk and
    /// asks the booru nothing. A search with posted days has none (`[]`); a sample that failed is
    /// taken again at the next call. A safe workspace stores nothing.
    Q_INVOKABLE void loadCover(const QVariantMap &search, const QJSValue &callback);
    void loadCover(const QVariantMap &search, std::function<void(const QVariantList &)> done);
    /// `loadCover` for a search that was just saved elsewhere.
    Q_INVOKABLE void keepCover(const QString &id);

    /// Samples the first results of `search` (a row of `savedSearches`) for its cover fan as
    /// `[{itemId, src, available, mediaRef, faceRef, tags}]` (`faceRef`: the picture of `src`) with the post's fields a file name can show (`id`,
    /// `mediaType`, `md5`, ...). It asks with the search's rating, media, order and booru, but not
    /// its posted days, which have to be resolved first. Random always samples the same sequence.
    /// `src` is the booru's own small preview when it has one, never the original file.
    /// The page may ask for many saved searches at once: the searches go out
    /// `kMaxPreviewRequests` at a time, one the booru turns away as rate limited is asked again
    /// once its wait is over, and the same search asked twice is sent once. A sample is kept for
    /// `kPreviewTtlMs` (until the workspace's safe mode or blacklist changes): asked again, it
    /// answers at once, and the search is still sent; `callback` is called a second time only if the first results changed. A
    /// failed search answers `[]` (not after a kept sample) and is not kept.
    /// `callback(picks)`.
    Q_INVOKABLE void loadPreview(const QVariantMap &search, const QJSValue &callback);
    void loadPreview(const QVariantMap &search, std::function<void(const QVariantList &)> done);

signals:
    void savedSearchesChanged();
    void contentChanged();

protected:
    void backendChanged() override;
    panbooru::backend::AlbumService *albumService() const;

private:
    static constexpr int kMaxPreviewRequests = 2;
    static constexpr qint64 kPreviewTtlMs = 10 * 60 * 1000;
    /// The longest one preview waits for rate limits in all before it answers `[]`.
    static constexpr qint64 kMaxPreviewWaitMs = 3 * 60 * 1000;

    using PreviewDone = std::function<void(const QVariantList &)>;
    struct PreviewWaiter {
        PreviewDone done;
        QVariantList shown; ///< the kept sample it was answered with
        bool answered = false;
    };
    struct PreviewJob {
        QString key;
        QString booru;
        QString query;
        QStringList ratings;
        QList<PreviewWaiter> waiting;
        qint64 waitedMs = 0;
    };
    struct CachedPreview {
        QVariantList picks;
        qint64 at = 0;
    };

    void setSearches(const QVariantList &list);
    void sendPreviews();
    void finishPreview(const std::shared_ptr<PreviewJob> &job, const QVariantList &picks, bool keep);

    QVariantList m_searches;
    SavedSearchesModel *m_model;
    QTimer m_debounce;
    bool m_loaded = false;

    std::deque<std::shared_ptr<PreviewJob>> m_previewQueue;
    QHash<QString, std::shared_ptr<PreviewJob>> m_previewJobs; ///< queued or out, by key
    QHash<QString, CachedPreview> m_previewCache;
    int m_previewsOut = 0;
    /// Runs while the booru's rate limit lasts; nothing is sent meanwhile.
    QTimer m_previewPause;
};
