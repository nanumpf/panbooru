#pragma once

// Adapters from the request bodies the tests were written with to the typed service methods.
// They keep the tests' fixtures readable; each one calls exactly one service method and waits.

#include "backend/library/albumservice.h"
#include "backend/library/itemservice.h"
#include "backend/notes/notesservice.h"
#include "backend/source/sourceservice.h"
#include "backend/jobs/collectionimportservice.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
#include "backendtestutil.h"

#include <QJsonArray>
#include <QJsonObject>
#include <memory>

namespace svc
{
using panbooru::backend::Backend;
using panbooru::backend::NotesService;
using panbooru::backend::Result;

inline Backend &be(Backend &b) { return b; }
inline Backend &be(Backend *b) { return *b; }
inline Backend &be(std::unique_ptr<Backend> &b) { return *b; }
/// Any fixture with a `backend` (unique_ptr<Backend>) member.
template <class Fixture> Backend &be(Fixture &f) { return *f.backend; }

inline QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &item : v.toArray())
        if (item.isString())
            out << item.toString();
    return out;
}
inline QString str(const QJsonValue &body, const char *key)
{
    return body.toObject().value(QLatin1String(key)).toString();
}

// ---- source --------------------------------------------------------------------------------
using panbooru::backend::SourceService;

inline Result search(Backend &b, const QJsonValue &body)
{
    const QJsonValue page = body.toObject().value("page");
    return runOn(b, &SourceService::search, str(body, "query"),
                 strings(body.toObject().value("ratings")),
                 page.isDouble() ? qint64(page.toDouble()) : qint64(0));
}
inline Result dateBounds(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::dateBounds, str(body, "from"), str(body, "to"),
                 str(body, "timeZone"));
}
inline Result post(Backend &b, const QString &id) { return runOn(b, &SourceService::postById, id); }
inline Result tags(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::tags, strings(body.toObject().value("names")));
}
inline Result autocomplete(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::autocomplete, str(body, "pattern"));
}
inline Result sourceStatus(Backend &b) { return runOn(b, &SourceService::status); }
inline Result settings(Backend &b) { return runOn(b, &SourceService::settings); }
inline Result saveSettings(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::saveSettings, str(body, "userId"), str(body, "apiKey"));
}
inline Result validateSettings(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::validateSettings, str(body, "userId"), str(body, "apiKey"));
}
inline Result clearSettings(Backend &b) { return runOn(b, &SourceService::clearSettings); }

// ---- library items: favorites and removals --------------------------------------------------
using panbooru::backend::library::ItemService;

inline Result notes(Backend &b, const QJsonValue &post)
{
    return runOn(b, &NotesService::notes, post.toObject());
}
inline Result addFavorite(Backend &b, const QJsonValue &post)
{
    return runOn(b, &ItemService::addFavorite, post.toObject());
}
inline Result removeFavorite(Backend &b, const QString &itemId)
{
    return runOn(b, &ItemService::removeFavorite, itemId);
}
inline Result removeFavorites(Backend &b, const QStringList &itemIds)
{
    return runOn(b, &ItemService::removeFavorites, itemIds);
}
inline Result lookupFavorites(Backend &b, const QStringList &remoteIds)
{
    return runOn(b, &ItemService::lookupFavorites, remoteIds);
}
inline Result favoriteSuggestions(Backend &b, const QString &pattern)
{
    return runOn(b, &ItemService::favoriteSuggestions, pattern);
}
/// The Favorites page object `{favorites, query, searched, explanation, sort}`.
inline Result favoritesPage(Backend &b, const QString &query = {}, const QString &sort = {},
                            panbooru::backend::library::SearchBlacklist::Mode blacklist =
                                panbooru::backend::library::SearchBlacklist::Mode::Show,
                            qint64 seed = 0)
{
    return runOn(b, &ItemService::favoritesPage, query, sort, seed, blacklist);
}
/// The open removal id ("" when none).
inline QString currentRemoval(Backend &b)
{
    return runOn(b, &ItemService::currentRemoval).data.toObject().value("removalId").toString();
}
inline Result undoRemoval(Backend &b, const QString &removalId)
{
    return runOn(b, &ItemService::undoRemoval, removalId);
}

// ---- albums and saved searches -------------------------------------------------------------
using panbooru::backend::AlbumService;

/// A string field, null when absent.
inline QString optStr(const QJsonValue &body, const char *key)
{
    const QJsonValue v = body.toObject().value(QLatin1String(key));
    return v.isUndefined() || v.isNull() ? QString() : v.toVariant().toString();
}
/// Cover slots from `{slots}` or a bare array; null entries become empty ids.
inline QStringList coverSlots(const QJsonValue &body)
{
    const QJsonValue input = body.isArray() ? body : body.toObject().value("slots");
    QStringList out;
    for (const QJsonValue &v : input.toArray())
        out << (v.isObject() ? v.toObject().value("itemId").toString() : v.toString());
    return out;
}

inline Result listAlbums(Backend &b) { return runOn(b, &AlbumService::listAlbums); }
inline Result album(Backend &b, const QString &id) { return runOn(b, &AlbumService::getAlbum, id); }
inline Result albumsPage(Backend &b) { return runOn(b, &AlbumService::albumsPage); }
inline Result albumPage(Backend &b, const QString &id, const QString &q = {},
                        const QString &sort = {},
                        panbooru::backend::library::SearchBlacklist::Mode blacklist =
                            panbooru::backend::library::SearchBlacklist::Mode::Show,
                        qint64 seed = 0)
{
    return runOn(b, &AlbumService::albumPage, id, q, sort, seed, blacklist);
}
inline Result memberships(Backend &b, const QString &itemId, const QString &remoteId)
{
    return runOn(b, &AlbumService::albumMemberships, itemId, remoteId);
}
inline Result albumLookup(Backend &b, const QString &albumId, const QStringList &remoteIds)
{
    return runOn(b, &AlbumService::albumLookup, albumId, remoteIds);
}
inline Result albumSuggestions(Backend &b, const QString &id, const QString &pattern)
{
    return runOn(b, &AlbumService::albumSuggestions, id, pattern);
}
inline Result createAlbum(Backend &b, const QJsonValue &body)
{
    return runOn(b, &AlbumService::createAlbum, str(body, "name"));
}
inline Result renameAlbum(Backend &b, const QString &id, const QJsonValue &body)
{
    return runOn(b, &AlbumService::renameAlbum, id, str(body, "name"));
}
inline Result pinAlbum(Backend &b, const QString &id, const QJsonValue &body)
{
    const QJsonObject o = body.toObject();
    const QJsonValue position = o.value("position");
    return runOn(b, &AlbumService::pinAlbum, id, o.value("pinned").toBool(),
                 position.isDouble() ? position.toInt() : -1, o.value("keepOpen").toBool());
}
inline Result showInSafeMode(Backend &b, const QString &id, const QJsonValue &body)
{
    return runOn(b, &AlbumService::setAlbumShownInSafeMode, id,
                 body.toObject().value("showInSafeMode").toBool());
}
inline Result openAlbum(Backend &b, const QString &id)
{
    return runOn(b, &AlbumService::openTemporaryAlbum, id);
}
inline Result closeAlbum(Backend &b, const QString &id)
{
    return runOn(b, &AlbumService::closeTemporaryAlbum, id);
}
inline Result albumCover(Backend &b, const QString &id, const QJsonValue &body)
{
    return runOn(b, &AlbumService::setAlbumCover, id, coverSlots(body));
}
inline Result deleteAlbum(Backend &b, const QString &id)
{
    return runOn(b, &AlbumService::deleteAlbum, id);
}
inline Result addAlbumItem(Backend &b, const QString &id, const QJsonValue &body)
{
    return runOn(b, &AlbumService::addAlbumItem, id, body.toObject());
}
inline Result removeAlbumItem(Backend &b, const QString &id, const QString &itemId)
{
    return runOn(b, &AlbumService::removeAlbumItem, id, itemId);
}
inline Result removeAlbumItems(Backend &b, const QString &id, const QStringList &itemIds)
{
    return runOn(b, &AlbumService::removeAlbumItems, id, itemIds);
}
inline Result listSaved(Backend &b, const QString &q = {}, const QString &type = {})
{
    return runOn(b, &AlbumService::listSavedSearches, q, type);
}
inline Result savedSearch(Backend &b, const QString &id)
{
    return runOn(b, &AlbumService::getSavedSearch, id);
}
inline Result openSaved(Backend &b, const QString &id)
{
    return runOn(b, &AlbumService::openSavedSearch, id);
}
inline Result matchSaved(Backend &b, const QJsonValue &body)
{
    return runOn(b, &AlbumService::matchSavedSearch, body.toObject());
}
inline Result createSaved(Backend &b, const QJsonValue &body)
{
    return runOn(b, &AlbumService::createSavedSearch, body.toObject(), optStr(body, "type"),
                 optStr(body, "name"));
}
inline Result updateSaved(Backend &b, const QString &id, const QJsonValue &body)
{
    return runOn(b, &AlbumService::updateSavedSearch, id, optStr(body, "name"),
                 optStr(body, "type"));
}
inline Result deleteSaved(Backend &b, const QString &id)
{
    return runOn(b, &AlbumService::deleteSavedSearch, id);
}
inline Result savedCover(Backend &b, const QString &id, const QJsonValue &body)
{
    return runOn(b, &AlbumService::setSavedSearchCover, id, coverSlots(body));
}

// ---- jobs, imports, originals ----------------------------------------------------------------
using panbooru::backend::CollectionImportService;
using panbooru::backend::JobService;
using panbooru::backend::OriginalStore;

inline Result jobs(Backend &b) { return runOn(b, &JobService::list); }
inline Result jobAction(Backend &b, const QString &id, const QString &action)
{
    if (action == "retry")
        return runOn(b, &JobService::retry, id);
    if (action == "dismiss")
        return runOn(b, &JobService::dismiss, id);
    if (action == "cancel")
        return runOn(b, &JobService::cancel, id);
    qFatal("unknown job action");
}
inline Result pauseJobs(Backend &b) { return runOn(b, &JobService::pauseAll); }
inline Result resumeJobs(Backend &b) { return runOn(b, &JobService::resumeAll); }
inline Result original(Backend &b, const QString &itemId) { return runOn(b, &OriginalStore::info, itemId); }

inline Result createImport(Backend &b, const QJsonValue &body)
{
    return runOn(b, &CollectionImportService::create, body.toObject());
}
inline Result getImport(Backend &b, const QString &id) { return runOn(b, &CollectionImportService::get, id); }
/// `action`: pause, resume, cancel, retry or dismiss.
inline Result importAction(Backend &b, const QString &id, const QString &action)
{
    using S = CollectionImportService;
    void (S::*m)(const QString &, panbooru::backend::Reply) =
        action == "pause"    ? &S::pause
        : action == "resume" ? &S::resume
        : action == "cancel" ? &S::cancel
        : action == "retry"  ? &S::retry
        : action == "dismiss" ? &S::dismiss
                             : nullptr;
    if (!m)
        qFatal("unknown import action");
    return runOn(b, m, id);
}
inline Result pauseImports(Backend &b) { return runOn(b, &CollectionImportService::pauseAll); }
inline Result resumeImports(Backend &b) { return runOn(b, &CollectionImportService::resumeAll); }
inline Result importFavorites(Backend &b, const QJsonValue &body)
{
    return runOn(b, &CollectionImportService::importGelbooruFavorites, str(body, "userId"));
}
inline Result removeFavoriteImports(Backend &b)
{
    return runOn(b, &CollectionImportService::removeGelbooruFavorites);
}

} // namespace svc
