#include "backend/library/albumservice.h"

#include "backend/library/album.h"
#include "backend/library/albumdeps.h"
#include "backend/library/collectioninput.h"
#include "backend/library/saved.h"
#include "backend/library/tagrefresh.h"
#include "core/collectionsort.h"
#include "core/safemode.h"
#include "backend/library/itemservice.h"
#include "backend/library/safesql.h"

#include <QDateTime>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QJsonArray>

#include <memory>

namespace panbooru::backend
{
using namespace collection;

namespace
{

/// Four cover slots from item ids (empty = unset), or nullopt when invalid.
std::optional<std::array<QString, 4>> coverSlots(const QStringList &slotIds)
{
    QJsonArray input;
    for (const QString &slot : slotIds)
        input.append(slot.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(slot));
    const auto parsed = parseCoverSlots(input);
    if (!parsed)
        return std::nullopt;
    return std::array<QString, 4>{(*parsed)[0], (*parsed)[1], (*parsed)[2], (*parsed)[3]};
}

QStringList slotList(const std::array<QString, 4> &slotIds)
{
    return QStringList(slotIds.begin(), slotIds.end());
}

Result albumMissing()
{
    return Result::notFound(QStringLiteral("Album was not found"));
}

Result savedMissing()
{
    return Result::notFound(QStringLiteral("Saved search was not found"));
}

QJsonValue optionalString(const QString &value)
{
    return value.isNull() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(value);
}

} // namespace

AlbumService::AlbumService(Backend &backend)
    : Service(backend), m_covers(backend, this),
      m_clock([] { return QDateTime::currentMSecsSinceEpoch(); })
{
    connect(&m_covers, &CoverWorker::coverChanged, this,
            [this](const QString &kind) { emit this->backend().changed(kind); });
}


void AlbumService::runDb(Reply reply, std::function<Result(QSqlDatabase &)> work,
                         const QStringList &kinds, std::function<void(const Result &)> after)
{
    auto out = std::make_shared<Result>();
    backend().db().run(
        [out, work = std::move(work)](QSqlDatabase &db) { *out = work(db); }, this,
        [this, out, reply = std::move(reply), kinds, after = std::move(after)] {
            // `after` first: it may emit LibraryDeltas, which go before the coarse changes.
            if (after)
                after(*out);
            if (out->ok)
                for (const QString &kind : kinds)
                    emit backend().changed(kind);
            reply(*out);
        });
}

void AlbumService::readDb(Reply reply, std::function<Result(QSqlDatabase &)> work)
{
    auto out = std::make_shared<Result>();
    backend().db().read([out, work = std::move(work)](QSqlDatabase &db) { *out = work(db); }, this,
                        [out, reply = std::move(reply)] { reply(*out); });
}

void AlbumService::refreshAutomaticCover(const QString &albumId)
{
    m_covers.refreshAlbum(albumId);
}

void AlbumService::keepCoverPreviews(const QString &albumId, const QStringList &slotIds)
{
    m_covers.persistManualPreviews(CoverTable::Albums, albumId, slotIds);
}

void AlbumService::refreshSavedSearchCover(const QString &id,
                                           const QList<cover::Candidate> &results)
{
    m_covers.refreshSavedSearch(id, results);
}

void AlbumService::fillSavedSearchCover(const QString &id,
                                        const QList<collection::CoverWorker::Sample> &samples)
{
    if (!backend().safeMode() && !backend().inMaintenance())
        m_covers.fillSavedSearch(id, samples);
}

// Free functions of `collection` share names with the methods below, so they are qualified.

// ---- albums ----

void AlbumService::listAlbums(Reply reply)
{
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    readDb(std::move(reply), [=](QSqlDatabase &db) {
        return Result::success(collection::listAlbumCollection(db, paths, safe, blacklist));
    });
}

void AlbumService::getAlbum(const QString &id, Reply reply)
{
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    readDb(std::move(reply), [=](QSqlDatabase &db) {
        const auto album = collection::readAlbum(db, paths, id, safe, blacklist);
        return album ? Result::success(*album) : albumMissing();
    });
}

void AlbumService::albumsPage(Reply reply)
{
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    readDb(std::move(reply), [=](QSqlDatabase &db) {
        QJsonObject page = collection::listAlbumCollection(db, paths, safe, blacklist);
        QJsonObject albumPosts;
        for (const QJsonValue &album : page.value("albums").toArray()) {
            const QString id = album.toObject().value("id").toString();
            albumPosts.insert(id, collection::albumPostsJson(db, id, safe, blacklist));
        }
        page.insert("albumPosts", albumPosts);
        return Result::success(page);
    });
}

void AlbumService::albumPage(const QString &id, const QString &query, const QString &rawSort,
                             qint64 seed, library::SearchBlacklist::Mode mode, Reply reply)
{
    const DataPaths paths = backend().paths();
    const QString sort = core::collectionSort(rawSort);
    library::refreshSavedTags(backend()); // non-blocking; shows on the next load
    const bool safe = backend().safeMode();
    const library::SearchBlacklist blacklist{mode, backend().blacklist()};
    readDb(std::move(reply), [=](QSqlDatabase &db) {
        const auto album = collection::readAlbum(db, paths, id, safe, blacklist.list);
        if (!album)
            return albumMissing();
        const SearchedPosts found =
            collection::searchAlbumPosts(db, id, query, sort, seed, safe, blacklist);
        return Result::success(QJsonObject{{"album", *album},
                                           {"posts", found.posts},
                                           {"query", query},
                                           {"searched", !query.isEmpty()},
                                           {"explanation", found.explanation},
                                           {"sort", sort}});
    });
}

void AlbumService::albumMemberships(const QString &itemId, const QString &remoteId, Reply reply)
{
    const bool safe = backend().safeMode();
    const library::PostRef post{remoteId, backend().postHashes().md5(remoteId)};
    readDb(std::move(reply),
           [=](QSqlDatabase &db) { return collection::albumMemberships(db, itemId, post, safe); });
}

void AlbumService::albumLookup(const QString &albumId, const QStringList &remoteIds, Reply reply)
{
    const bool safe = backend().safeMode();
    const QList<library::PostRef> posts = library::postRefs(backend().postHashes(), remoteIds);
    readDb(std::move(reply),
           [=](QSqlDatabase &db) { return collection::albumLookup(db, albumId, posts, safe); });
}

void AlbumService::albumSuggestions(const QString &id, const QString &pattern, Reply reply)
{
    const bool safe = backend().safeMode();
    readDb(std::move(reply), [=](QSqlDatabase &db) {
        if (!collection::albumExists(db, id, safe))
            return albumMissing();
        return Result::success(
            QJsonObject{{"suggestions", collection::suggestAlbumTags(db, id, pattern, safe)}});
    });
}

void AlbumService::createAlbum(const QString &name, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::createAlbum(db, paths, name, at, safe, blacklist);
        },
        {"albums"});
}

void AlbumService::renameAlbum(const QString &id, const QString &name, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::renameAlbum(db, paths, id, name, at, safe, blacklist);
        },
        {"albums"});
}

void AlbumService::pinAlbum(const QString &id, bool pinned, int position, bool keepOpen,
                            Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    const std::optional<int> where = position >= 0 ? std::optional<int>(position) : std::nullopt;
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::pinAlbum(db, paths, id, pinned, where, keepOpen, at, safe, blacklist);
        },
        {"albums"});
}

void AlbumService::setAlbumShownInSafeMode(const QString &id, bool show, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::setAlbumShownInSafeMode(db, paths, id, show, at, safe, blacklist);
        },
        {"albums"});
}

void AlbumService::openTemporaryAlbum(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::openTemporaryAlbum(db, paths, id, at, safe, blacklist);
        },
        {"albums"});
}

void AlbumService::closeTemporaryAlbum(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::closeTemporaryAlbum(db, paths, id, safe, blacklist);
        },
        {"albums"});
}

void AlbumService::setAlbumCover(const QString &id, const QStringList &slotIds, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const auto slotsCopy = coverSlots(slotIds);
    if (!slotsCopy) {
        reply(Result::badRequest(QStringLiteral("Cover is invalid")));
        return;
    }
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    auto written = std::make_shared<std::array<QString, 4>>(*slotsCopy);
    runDb(
        std::move(reply),
        [=, slotIds = *slotsCopy](QSqlDatabase &db) {
            return collection::saveAlbumCover(db, paths, id, slotIds, at, safe, blacklist,
                                              written.get());
        },
        {"albums"},
        [=, this](const Result &result) {
            if (result.ok)
                m_covers.persistManualPreviews(CoverTable::Albums, id, slotList(*written));
        });
}

void AlbumService::deleteAlbum(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) { return collection::deleteAlbum(db, paths, id, safe); },
        {"albums", "items"});
}

void AlbumService::discardAlbum(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) { return collection::discardAlbum(db, paths, id, safe); },
        {"albums", "items"});
}

void AlbumService::addAlbumItem(const QString &albumId, const QJsonObject &body, Reply reply)
{
    if (refuseWrite(reply))
        return;
    // A remote post names its file by an opaque ref; the URL behind it is backend-only.
    const QJsonObject post =
        library::withPostMd5(backend().postHashes(), backend().remoteMedia().withFileUrl(body));
    auto added = std::make_shared<bool>(false);
    const bool safe = backend().safeMode();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            if (!collection::albumExists(db, albumId, safe))
                return albumMissing();
            if (post.isEmpty())
                return Result::badRequest(QStringLiteral("Post metadata is invalid"));
            if (safe && !library::isSafeSaveRequest(db, post))
                return Result::notFound(QStringLiteral("Post was not found"));
            const AlbumSave saved = collection::saveAlbumItem(db, post, albumId, at);
            *added = saved.added;
            return saved.result;
        },
        {"albums", "items", "jobs"},
        [=, this](const Result &result) {
            if (result.ok && *added) {
                emit backend().delta({LibraryDelta::Kind::AlbumItemAdded,
                                      result.data.toObject().value("itemId").toString(), {}, albumId});
                m_covers.refreshAlbum(albumId);
            }
        });
}

void AlbumService::removeAlbumItem(const QString &albumId, const QString &itemId, Reply reply)
{
    removeAlbumItems(albumId, {itemId}, std::move(reply));
}

void AlbumService::removeAlbumItems(const QString &albumId, const QStringList &itemIds, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            QStringList visible = itemIds;
            if (safe && !collection::albumExists(db, albumId, true))
                visible.clear();
            else if (safe)
                visible.removeIf([&db](const QString &id) { return !library::isSafeItem(db, id); });
            const QStringList removed =
                visible.isEmpty() ? visible
                                  : collection::removeAlbumMemberships(db, paths, albumId, visible, at);
            if (removed.isEmpty()) {
                for (const QString &itemId : std::as_const(visible))
                    if (collection::inAlbum(db, albumId, itemId)) // still
                        return Result::notStored();
                return Result::notFound(QStringLiteral("Album post was not found"));
            }
            return Result::success(
                QJsonObject{{"removed", true}, {"itemIds", QJsonArray::fromStringList(removed)}});
        },
        {"albums", "items"},
        [=, this](const Result &result) {
            if (!result.ok)
                return;
            const QJsonArray removed = result.data.toObject().value("itemIds").toArray();
            for (const QJsonValue &id : removed)
                emit backend().delta({LibraryDelta::Kind::AlbumItemRemoved, id.toString(), {}, albumId});
        });
}

void AlbumService::takeBackAlbumItem(const QString &albumId, const QString &itemId, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            const bool visible = !safe || (collection::albumExists(db, albumId, true)
                                           && library::isSafeItem(db, itemId));
            if (!visible || !collection::takeBackAlbumMembership(db, paths, albumId, itemId, at))
                return visible && collection::inAlbum(db, albumId, itemId) // still
                           ? Result::notStored()
                           : Result::notFound(QStringLiteral("Album post was not found"));
            return Result::success(QJsonObject{{"removed", true}});
        },
        {"albums", "items"},
        [=, this](const Result &result) {
            if (result.ok)
                emit backend().delta({LibraryDelta::Kind::AlbumItemRemoved, itemId, {}, albumId});
        });
}

// ---- saved searches ----

void AlbumService::listSavedSearches(const QString &q, const QString &rawType, Reply reply)
{
    QString type;
    if (!rawType.isEmpty()) {
        const TypeParse parsed = readSavedSearchType(rawType);
        if (!parsed.ok) {
            reply(Result::badRequest(QStringLiteral("Saved search type is invalid")));
            return;
        }
        type = parsed.type;
    }
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    readDb(std::move(reply), [=](QSqlDatabase &db) {
        return Result::success(QJsonObject{
            {"savedSearches", collection::listSavedSearches(db, paths, q, type, safe,
                                            blacklist)}});
    });
}

void AlbumService::getSavedSearch(const QString &id, Reply reply)
{
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    readDb(std::move(reply), [=](QSqlDatabase &db) {
        const auto search = collection::readSavedSearch(db, paths, id, safe, blacklist);
        return search ? Result::success(*search) : savedMissing();
    });
}

void AlbumService::openSavedSearch(const QString &id, Reply reply)
{
    getSavedSearch(id, std::move(reply));
}

void AlbumService::matchSavedSearch(const QJsonObject &applied, Reply reply)
{
    const AppliedParse parsed = readAppliedSearch(applied);
    if (!parsed.ok) {
        reply(Result::badRequest(parsed.message));
        return;
    }
    const AppliedSearch search = parsed.applied;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    runDb(std::move(reply), [=](QSqlDatabase &db) {
        return collection::matchSavedSearch(db, paths, search, safe,
                                            blacklist);
    });
}

void AlbumService::createSavedSearch(const QJsonObject &applied, const QString &rawType,
                                     const QString &rawName, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const AppliedParse parsed = readAppliedSearch(applied);
    if (!parsed.ok) {
        reply(Result::badRequest(parsed.message));
        return;
    }
    const TypeParse type = readSavedSearchType(rawType.isEmpty() ? QJsonValue(QJsonValue::Undefined)
                                                                 : QJsonValue(rawType));
    if (!type.ok) {
        reply(Result::badRequest(QStringLiteral("Saved search type is invalid")));
        return;
    }
    const NameParse name = readSavedSearchName(optionalString(rawName));
    if (!name.ok) {
        reply(Result::badRequest(QStringLiteral("Saved search name is invalid")));
        return;
    }
    const AppliedSearch search = parsed.applied;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::createSavedSearch(db, paths, search, type.type, name.name, at, safe,
                                            blacklist);
        },
        {"saved"});
}

void AlbumService::updateSavedSearch(const QString &id, const QString &rawName,
                                     const QString &rawType, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const TypeParse type = readSavedSearchType(rawType.isEmpty() ? QJsonValue(QJsonValue::Undefined)
                                                                 : QJsonValue(rawType));
    if (!type.ok) {
        reply(Result::badRequest(QStringLiteral("Saved search type is invalid")));
        return;
    }
    const NameParse name = readSavedSearchName(optionalString(rawName));
    if (!name.ok) {
        reply(Result::badRequest(QStringLiteral("Saved search name is invalid")));
        return;
    }
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            return collection::updateSavedSearch(db, paths, id, name.name, type.type, at, safe,
                                            blacklist);
        },
        {"saved"});
}

void AlbumService::deleteSavedSearch(const QString &id, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const DataPaths paths = backend().paths();
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) { return collection::deleteSavedSearch(db, paths, id); },
        {"saved"});
}

void AlbumService::setSavedSearchCover(const QString &id, const QStringList &slotIds, Reply reply)
{
    setPicturedSavedSearchCover(id, slotIds, {}, std::move(reply));
}

void AlbumService::setPicturedSavedSearchCover(const QString &id, const QStringList &slotIds,
                                               const QHash<QString, CoverImage> &images,
                                               Reply reply)
{
    if (refuseWrite(reply))
        return;
    const auto parsed = coverSlots(slotIds);
    if (!parsed) {
        reply(Result::badRequest(QStringLiteral("Cover is invalid")));
        return;
    }
    const auto slotsCopy = *parsed;
    const DataPaths paths = backend().paths();
    const bool safe = backend().safeMode();
    const core::BlacklistList blacklist = backend().blacklist();
    const qint64 at = now();
    // A slot is a remote post id (or a library item id). Unless every slot is known to be
    // General, the cover is marked unsafe and a safe workspace shows none.
    QStringList unknown;
    for (const QString &slot : slotsCopy)
        if (!slot.isNull() && !backend().ratings().isSafePost(slot))
            unknown.append(slot);
    QHash<QString, CoverPost> posts;
    QHash<QString, QString> refs;
    for (auto it = images.begin(); it != images.end(); ++it) {
        posts.insert(it.key(), it->post);
        refs.insert(it.key(), it->mediaRef);
    }
    runDb(
        std::move(reply),
        [=](QSqlDatabase &db) {
            bool unsafe = false;
            for (const QString &slot : unknown)
                unsafe = unsafe || !library::isSafeItem(db, slot);
            if (safe && unsafe)
                return Result::badRequest(QStringLiteral("Cover image is not available"));
            return collection::saveSavedSearchCover(db, paths, id, slotsCopy, at, unsafe, safe,
                                                    blacklist, posts);
        },
        {"saved"},
        [=, this](const Result &result) {
            if (result.ok)
                m_covers.persistManualPreviews(CoverTable::SavedSearches, id, slotList(slotsCopy), refs);
        });
}
} // namespace panbooru::backend
