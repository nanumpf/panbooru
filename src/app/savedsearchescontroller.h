#pragma once

#include "backendaccess.h"

namespace panbooru::backend
{
class AlbumService;
}

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "core/postkey.h"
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
    /// saved (`matchId` names it).
    Q_INVOKABLE void createSaved(const QVariantMap &body, const QJSValue &callback = QJSValue());
    void createSaved(const QVariantMap &body, Done done);
    /// `body`: {name, type}.
    Q_INVOKABLE void update(const QString &id, const QVariantMap &body,
                            const QJSValue &callback = QJSValue());
    void update(const QString &id, const QVariantMap &body, Done done);
    Q_INVOKABLE void remove(const QString &id, const QJSValue &callback = QJSValue());
    void remove(const QString &id, Done done);
    /// `data.exploration` describes the view to open in Explore.
    Q_INVOKABLE void open(const QString &id, const QJSValue &callback = QJSValue());
    void open(const QString &id, Done done);
    Q_INVOKABLE void setCover(const QString &id, const QVariantList &coverIds,
                              const QJSValue &callback = QJSValue());
    void setCover(const QString &id, const QVariantList &coverIds, Done done);
    /// The saved search equal to an applied search, if any (`data` is that search or null).
    Q_INVOKABLE void match(const QVariantMap &appliedSearch, const QJSValue &callback = QJSValue());
    void match(const QVariantMap &appliedSearch, Done done);

    /// Page data of the saved page: `data` is `{savedSearches}`.
    Q_INVOKABLE void loadPage(const QJSValue &callback = QJSValue());
    void loadPage(Done done);

    /// Samples the first results of a saved query for its cover fan (`posts` of a source search
    /// on `booru`) as `[{itemId, src, available, tags}]`, with the post's fields
    /// a file name can show (`id`, `mediaType`, `md5`, ...). `callback(picks)`.
    Q_INVOKABLE void loadPreview(const QString &query, const QStringList &ratings,
                                 const QJSValue &callback,
                                 const QString &booru = panbooru::core::kGelbooru);
    void loadPreview(const QString &query, const QStringList &ratings,
                     std::function<void(const QVariantList &)> done,
                     const QString &booru = panbooru::core::kGelbooru);

signals:
    void savedSearchesChanged();
    void contentChanged();

protected:
    void backendChanged() override;
    panbooru::backend::AlbumService *albumService() const;

private:
    void setSearches(const QVariantList &list);

    QVariantList m_searches;
    SavedSearchesModel *m_model;
    QTimer m_debounce;
    bool m_loaded = false;
};
