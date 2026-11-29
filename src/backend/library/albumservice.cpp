#include "backend/library/albumservice.h"

#include "backend/library/album.h"
#include "backend/library/albumdeps.h"
#include "backend/library/collectioninput.h"
#include "backend/library/layout.h"
#include "backend/library/saved.h"
#include "backend/library/tagrefresh.h"
#include "core/collectionsort.h"
#include "core/safemode.h"
#include "backend/library/itemservice.h"
#include "backend/library/safesql.h"

#include <QDateTime>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QUrlQuery>

#include <memory>

namespace panbooru::backend
{
using namespace collection;

namespace
{

constexpr const char *kAlbums = "/api/library/albums";
constexpr const char *kSaved = "/api/library/saved-searches";

QString param(const Request &request, const char *name)
{
    return request.params.value(QLatin1String(name)).toString();
}

QString queryValue(const Request &request, const char *name)
{
    return request.query.queryItemValue(QLatin1String(name), QUrl::FullyDecoded);
}

QJsonValue field(const Request &request, const char *key)
{
    return request.body.isObject() ? request.body.toObject().value(QLatin1String(key))
                                   : QJsonValue(QJsonValue::Undefined);
}

/// Cover slots from a bare array or `{slots}`.
std::optional<std::array<QString, 4>> coverSlots(const Request &request)
{
    const QJsonValue input = request.body.isArray() ? request.body : field(request, "slots");
    const auto parsed = parseCoverSlots(input);
    if (!parsed)
        return std::nullopt;
    return std::array<QString, 4>{(*parsed)[0], (*parsed)[1], (*parsed)[2], (*parsed)[3]};
}

QStringList slotList(const std::array<QString, 4> &slotIds)
{
    return QStringList(slotIds.begin(), slotIds.end());
}

Result invalid(const QString &message)
{
    return Result::badRequest(message);
}

} // namespace

AlbumService::AlbumService(Backend &backend)
    : Service(backend), m_covers(backend, this),
      m_clock([] { return QDateTime::currentMSecsSinceEpoch(); })
{
    connect(&m_covers, &CoverWorker::coverChanged, this,
            [this](const QString &kind) { emit this->backend().changed(kind); });
    // `albums`, `albumSidebar` and `savedSearches` of every PAGEDATA layout.
    registerLayoutProvider(
        QStringLiteral("collections"),
        [this](std::function<void(QJsonObject)> done) {
            auto out = std::make_shared<QJsonObject>();
            const DataPaths paths = this->backend().paths();
            const bool safe = this->backend().safeMode();
            this->backend().db().run(
                [out, paths, safe](QSqlDatabase &db) {
                    *out = collectionLayoutParts(db, paths, safe);
                },
                this,
                [out, done = std::move(done)] { done(*out); });
        },
        this);
}

AlbumService::~AlbumService()
{
    unregisterLayoutProviders(this);
}

Reply AlbumService::withLayout(Reply reply)
{
    return [reply = std::move(reply)](const Result &result) {
        if (!result.ok) {
            reply(result);
            return;
        }
        collectLayout([reply, result](QJsonObject layout) {
            Result wrapped = result;
            wrapped.data = QJsonObject{{"layout", layout}, {"page", result.data}};
            reply(wrapped);
        });
    };
}

void AlbumService::runDb(Reply reply, std::function<Result(QSqlDatabase &)> work,
                         const QStringList &kinds, std::function<void(const Result &)> after)
{
    auto out = std::make_shared<Result>();
    backend().db().run(
        [out, work = std::move(work)](QSqlDatabase &db) { *out = work(db); }, this,
        [this, out, reply = std::move(reply), kinds, after = std::move(after)] {
            if (out->ok)
                for (const QString &kind : kinds)
                    emit backend().changed(kind);
            if (after)
                after(*out);
            reply(*out);
        });
}

void AlbumService::refreshAutomaticCover(const QString &albumId)
{
    m_covers.refreshAlbum(albumId);
}

void AlbumService::refreshSavedSearchCover(const QString &id,
                                           const QList<cover::Candidate> &results)
{
    m_covers.refreshSavedSearch(id, results);
}

void AlbumService::registerRoutes(Router &router)
{
    const QString albums = QLatin1String(kAlbums);
    const QString saved = QLatin1String(kSaved);
    const DataPaths paths = backend().paths();

    // ---- albums ----
    // Every handler reads safe mode when the request arrives (docs/SAFE-MODE-PLAN.md).
    router.add("GET", albums, [=, this](const Request &, Reply reply) {
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [=, this](QSqlDatabase &db) {
            return Result::success(listAlbumCollection(db, paths, safe));
        });
    });
    // Registered before `/:id` so "membership" is not read as an album id.
    router.add("GET", albums + "/membership", [=, this](const Request &request, Reply reply) {
        const QString itemId = queryValue(request, "itemId");
        const QString remoteId = queryValue(request, "remoteId");
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [=, this](QSqlDatabase &db) {
            return albumMemberships(db, itemId, remoteId, safe);
        });
    });
    router.add("GET", "/api/library/album-lookup", [=, this](const Request &request, Reply reply) {
        const QString albumId = queryValue(request, "albumId");
        QStringList remoteIds;
        for (const QString &value : request.query.allQueryItemValues("remoteId", QUrl::FullyDecoded))
            remoteIds.append(value);
        const bool safe = backend().safeMode();
        runDb(std::move(reply),
              [=, this](QSqlDatabase &db) { return albumLookup(db, albumId, remoteIds, safe); });
    });
    router.add("POST", albums, [=, this](const Request &request, Reply reply) {
        const QString name = field(request, "name").toString();
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) { return createAlbum(db, paths, name, now(), safe); },
            {"albums"});
    });
    router.add("POST", albums + "/:id/name", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const QString name = field(request, "name").toString();
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) { return renameAlbum(db, paths, id, name, now(), safe); },
            {"albums"});
    });
    router.add("POST", albums + "/:id/pin", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const QJsonValue body = request.body;
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) { return pinAlbum(db, paths, id, body, now(), safe); },
            {"albums"});
    });
    router.add("POST", albums + "/:id/show-in-safe-mode", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const QJsonValue body = request.body;
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) {
                return setAlbumShownInSafeMode(db, paths, id, body, now(), safe);
            },
            {"albums"});
    });
    router.add("POST", albums + "/:id/open", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) { return openTemporaryAlbum(db, paths, id, now(), safe); },
            {"albums"});
    });
    router.add("DELETE", albums + "/:id/open", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) { return closeTemporaryAlbum(db, paths, id, safe); },
            {"albums"});
    });
    router.add("PUT", albums + "/:id/cover", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const auto slotIds = coverSlots(request);
        if (!slotIds) {
            reply(invalid(QStringLiteral("Cover is invalid")));
            return;
        }
        const auto slotsCopy = *slotIds;
        const bool safe = backend().safeMode();
        auto written = std::make_shared<std::array<QString, 4>>(slotsCopy);
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) {
                return saveAlbumCover(db, paths, id, slotsCopy, now(), safe, written.get());
            },
            {"albums"},
            [=, this](const Result &result) {
                if (result.ok)
                    m_covers.persistManualPreviews(CoverTable::Albums, id, slotList(*written));
            });
    });
    router.add("GET", albums + "/:id", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [=, this](QSqlDatabase &db) {
            const auto album = readAlbum(db, paths, id, safe);
            return album ? Result::success(*album)
                         : Result::notFound(QStringLiteral("Album was not found"));
        });
    });
    router.add("DELETE", albums + "/:id", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) { return deleteAlbum(db, paths, id, safe); },
            {"albums", "items"});
    });
    router.add("GET", albums + "/:id/suggestions", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const QString pattern = queryValue(request, "pattern");
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [=, this](QSqlDatabase &db) {
            if (!albumExists(db, id, safe))
                return Result::notFound(QStringLiteral("Album was not found"));
            return Result::success(
                QJsonObject{{"suggestions", suggestAlbumTags(db, id, pattern, safe)}});
        });
    });
    router.add("POST", albums + "/:id/items", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const QJsonObject body = request.body.toObject();
        const bool hasBody = request.body.isObject();
        auto added = std::make_shared<bool>(false);
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) {
                if (!albumExists(db, id, safe))
                    return Result::notFound(QStringLiteral("Album was not found"));
                if (!hasBody)
                    return invalid(QStringLiteral("Post metadata is invalid"));
                if (safe && !library::isSafeSaveRequest(db, body))
                    return Result::notFound(QStringLiteral("Post was not found"));
                const AlbumSave saved = saveAlbumItem(db, body, id, now());
                *added = saved.added;
                return saved.result;
            },
            {"albums", "items", "jobs"},
            [=, this](const Result &result) {
                if (result.ok && *added)
                    m_covers.refreshAlbum(id);
            });
    });
    router.add("DELETE", albums + "/:id/items/:itemId", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const QString itemId = param(request, "itemId");
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) {
                if (safe && (!albumExists(db, id, true) || !library::isSafeItem(db, itemId)))
                    return Result::notFound(QStringLiteral("Album post was not found"));
                if (!removeAlbumMembership(db, paths, id, itemId, now()))
                    return Result::notFound(QStringLiteral("Album post was not found"));
                return Result::success(QJsonObject{{"removed", true}});
            },
            {"albums", "items"});
    });

    // ---- saved searches ----
    router.add("GET", saved, [=, this](const Request &request, Reply reply) {
        const QString rawType = queryValue(request, "type");
        QString type;
        if (!rawType.isEmpty()) {
            const TypeParse parsed = readSavedSearchType(rawType);
            if (!parsed.ok) {
                reply(invalid(QStringLiteral("Saved search type is invalid")));
                return;
            }
            type = parsed.type;
        }
        const QString q = queryValue(request, "q");
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [=, this](QSqlDatabase &db) {
            return Result::success(
                QJsonObject{{"savedSearches", listSavedSearches(db, paths, q, type, safe)}});
        });
    });
    router.add("POST", saved, [=, this](const Request &request, Reply reply) {
        const AppliedParse applied = readAppliedSearch(request.body);
        if (!applied.ok) {
            reply(invalid(applied.message));
            return;
        }
        const TypeParse type = readSavedSearchType(field(request, "type"));
        if (!type.ok) {
            reply(invalid(QStringLiteral("Saved search type is invalid")));
            return;
        }
        const NameParse name = readSavedSearchName(field(request, "name"));
        if (!name.ok) {
            reply(invalid(QStringLiteral("Saved search name is invalid")));
            return;
        }
        const AppliedSearch search = applied.applied;
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) {
                return createSavedSearch(db, paths, search, type.type, name.name, now(), safe);
            },
            {"saved"});
    });
    router.add("POST", saved + "/match", [=, this](const Request &request, Reply reply) {
        const AppliedParse applied = readAppliedSearch(request.body);
        if (!applied.ok) {
            reply(invalid(applied.message));
            return;
        }
        const AppliedSearch search = applied.applied;
        const bool safe = backend().safeMode();
        runDb(std::move(reply),
              [=, this](QSqlDatabase &db) { return matchSavedSearch(db, paths, search, safe); });
    });
    router.add("PUT", saved + "/:id/cover", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const auto slotIds = coverSlots(request);
        if (!slotIds) {
            reply(invalid(QStringLiteral("Cover is invalid")));
            return;
        }
        const auto slotsCopy = *slotIds;
        const bool safe = backend().safeMode();
        // A slot is a remote post id (or a library item id). Unless every slot is known to be
        // General, the cover is marked unsafe and a safe workspace shows none.
        QStringList unknown;
        for (const QString &slot : slotsCopy)
            if (!slot.isNull() && !backend().ratings().isSafePost(slot))
                unknown.append(slot);
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) {
                bool unsafe = false;
                for (const QString &slot : unknown)
                    unsafe = unsafe || !library::isSafeItem(db, slot);
                if (safe && unsafe)
                    return Result::badRequest(QStringLiteral("Cover image is not available"));
                return saveSavedSearchCover(db, paths, id, slotsCopy, now(), unsafe, safe);
            },
            {"saved"},
            [=, this](const Result &result) {
                if (result.ok)
                    m_covers.persistManualPreviews(CoverTable::SavedSearches, id,
                                                   slotList(slotsCopy));
            });
    });
    router.add("POST", saved + "/:id/open", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [=, this](QSqlDatabase &db) {
            const auto search = readSavedSearch(db, paths, id, safe);
            return search ? Result::success(*search)
                          : Result::notFound(QStringLiteral("Saved search was not found"));
        });
    });
    router.add("GET", saved + "/:id", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const bool safe = backend().safeMode();
        runDb(std::move(reply), [=, this](QSqlDatabase &db) {
            const auto search = readSavedSearch(db, paths, id, safe);
            return search ? Result::success(*search)
                          : Result::notFound(QStringLiteral("Saved search was not found"));
        });
    });
    router.add("POST", saved + "/:id", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const TypeParse type = readSavedSearchType(field(request, "type"));
        if (!type.ok) {
            reply(invalid(QStringLiteral("Saved search type is invalid")));
            return;
        }
        const NameParse name = readSavedSearchName(field(request, "name"));
        if (!name.ok) {
            reply(invalid(QStringLiteral("Saved search name is invalid")));
            return;
        }
        const bool safe = backend().safeMode();
        runDb(
            std::move(reply),
            [=, this](QSqlDatabase &db) {
                return updateSavedSearch(db, paths, id, name.name, type.type, now(), safe);
            },
            {"saved"});
    });
    router.add("DELETE", saved + "/:id", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        runDb(
            std::move(reply), [=, this](QSqlDatabase &db) { return deleteSavedSearch(db, paths, id); },
            {"saved"});
    });

    // ---- page data (replaces SvelteKit __data.json): {layout, page} ----
    router.add("PAGEDATA", "/albums", [=, this](const Request &, Reply reply) {
        const bool safe = backend().safeMode();
        runDb(withLayout(std::move(reply)), [=](QSqlDatabase &db) {
            const QJsonObject collectionData = listAlbumCollection(db, paths, safe);
            QJsonObject albumPosts;
            for (const QJsonValue &album : collectionData.value("albums").toArray()) {
                const QString id = album.toObject().value("id").toString();
                albumPosts.insert(id, albumPostsJson(db, id, safe));
            }
            QJsonObject page = collectionData;
            page.insert("albumPosts", albumPosts);
            return Result::success(page);
        });
    });
    router.add("PAGEDATA", "/albums/:id", [=, this](const Request &request, Reply reply) {
        const QString id = param(request, "id");
        const bool searched = request.query.hasQueryItem("q");
        const QString query = queryValue(request, "q");
        const QString sort = core::collectionSort(queryValue(request, "sort"));
        library::refreshSavedTags(backend()); // non-blocking; shows on the next load
        const bool safe = backend().safeMode();
        runDb(withLayout(std::move(reply)), [=](QSqlDatabase &db) {
            const auto album = readAlbum(db, paths, id, safe);
            if (!album)
                return Result::notFound(QStringLiteral("Album was not found"));
            const SearchedPosts found = searchAlbumPosts(db, id, query, sort, safe);
            return Result::success(QJsonObject{{"album", *album},
                                               {"posts", found.posts},
                                               {"query", query},
                                               {"searched", searched},
                                               {"explanation", found.explanation},
                                               {"sort", sort}});
        });
    });
    router.add("PAGEDATA", "/saved", [=, this](const Request &, Reply reply) {
        const bool safe = backend().safeMode();
        runDb(withLayout(std::move(reply)), [=](QSqlDatabase &db) {
            return Result::success(
                QJsonObject{{"savedSearches", listSavedSearches(db, paths, {}, {}, safe)}});
        });
    });
}

} // namespace panbooru::backend
