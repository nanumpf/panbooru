#pragma once

#include "core/blacklist.h"

#include "backend/library/collectioninput.h"
#include "backend/library/itemstore.h"
#include "backend/source/boorusearch.h"
#include "core/booruprofile.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <optional>

/// Persistence half of the collection-import queue (port of `collection-import.ts`). Everything
/// here runs on the DbThread connection and mirrors the legacy SQL; the service
/// (`collectionimportservice.h`) drives it. Native change: a lease is no longer what keeps a row
/// safe. The service claims one row at a time in memory, and a startup recovery step puts rows left
/// `leased` by a crash back to `queued`; `lease_until` is still written so the row means the same
/// thing as before.
namespace panbooru::backend::jobs
{

constexpr int kImportPageLimit = 20;
constexpr qint64 kImportLeaseMs = 60'000;

struct ImportRow {
    QString id;
    QString operation;       ///< "add" | "remove"
    QString destinationKind; ///< "favorite" | "album"
    QString destinationAlbumId;
    QString sourceKind; ///< gelbooru | favorites | album | saved-search | gelbooru-favorites
    /// The booru a remote source searches, fixed at creation: "gelbooru" or a host. Rows from
    /// before boorus read "gelbooru"; local sources and Gelbooru favorites are "gelbooru".
    QString booru = QStringLiteral("gelbooru");
    QString sourceAlbumId;
    QString query;
    QString rating; ///< JSON array text
    QString media;  ///< JSON array text
    QString sort;
    QString postedFrom;
    QString postedTo;
    std::optional<qint64> fromId;
    std::optional<qint64> toId;
    qint64 randomSeed = 0;
    QString excludedIds; ///< JSON array text
    /// Tag blacklist fixed when the import was queued (docs/features/tag-blacklist.md): JSON
    /// `{tags, ratings}` text, empty when none. Remote sources only.
    QString blacklist;
    /// Queued in a safe workspace. Stored, because it can run or resume under another one.
    bool safe = false;
    int pageCursor = 0;
    int addedCount = 0;
    int examinedCount = 0;
    std::optional<qint64> total;
    QString state;
    QString phase;
    QString error;

    bool remoteSource() const
    {
        return sourceKind == QLatin1String("gelbooru") || sourceKind == QLatin1String("saved-search");
    }
    /// Queued in a safe workspace, an import of a search only adds or removes General posts, the
    /// ones shown there (docs/SAFE-MODE-PLAN.md section 4). The Gelbooru favorites import takes
    /// everything.
    bool generalOnly() const { return safe && !gelbooruFavorites(); }
    bool gelbooruFavorites() const { return sourceKind == QLatin1String("gelbooru-favorites"); }
};

struct CreateResult {
    bool ok = false;
    QString code; ///< BAD_REQUEST, NOT_FOUND or CONFLICT
    QString message;
    QJsonObject view;
    QString id;
};

/// Draft fields come from the request; `fromId`/`toId` are resolved by the service from the
/// posted dates (never read from a request body). With `safe` (a safe workspace), an album not
/// marked "Show in safe mode" reads as not found, as source or destination, and only General posts are
/// added or removed (ImportRow::generalOnly). `blacklist` is stored with a Gelbooru or
/// saved-search import and sent with each of its pages; other sources ignore it. A remote source
/// stores the draft's `booru` (absent or empty: Gelbooru; BAD_REQUEST when it is not a booru id)
/// and of its `excludedIds` (post keys) only the ids of that booru (core::idsOnBooru); whether
/// the booru can run the search is the service's check.
CreateResult createImport(QSqlDatabase &db, const QJsonObject &draft, std::optional<qint64> fromId,
                          std::optional<qint64> toId, qint64 now, bool safe = false,
                          const core::BlacklistList &blacklist = {});
CreateResult createGelbooruFavoriteImport(QSqlDatabase &db, const QString &userId, qint64 now);

std::optional<ImportRow> readImport(QSqlDatabase &db, const QString &id);
QJsonObject importView(QSqlDatabase &db, const ImportRow &row);
/// Safe mode: false when `safe` and the row's source or destination album is not marked "Show in
/// safe mode", so a safe workspace never sees the import (nor the album's name).
bool importVisible(QSqlDatabase &db, const ImportRow &row, bool safe);
/// The `{import}` payload of a stored row, or nullopt (also when not `importVisible`).
std::optional<QJsonObject> readImportView(QSqlDatabase &db, const QString &id, bool safe = false);
/// Open imports (queued, leased, paused, failed) for `JobService::list` `imports`, without
/// failures superseded by a newer attempt. With `safe`, only `importVisible` rows. Reads only.
QJsonArray listImports(QSqlDatabase &db, bool safe = false);
/// Deletes those superseded failures and the post lists nobody needs (`dropEntries`). Run at
/// startup and when an import is created.
void dropSuperseded(QSqlDatabase &db);

bool pauseImport(QSqlDatabase &db, const QString &id, qint64 now);
int pauseAllImports(QSqlDatabase &db, qint64 now);
bool resumeImport(QSqlDatabase &db, const QString &id, qint64 now);
int resumeAllImports(QSqlDatabase &db, qint64 now);
bool cancelImport(QSqlDatabase &db, const QString &id, qint64 now);
int cancelGelbooruFavoriteImports(QSqlDatabase &db, qint64 now);
bool retryImport(QSqlDatabase &db, const QString &id, qint64 now);
bool dismissImport(QSqlDatabase &db, const QString &id);

/// Startup recovery: rows a crash left `leased` go back to `queued`. Returns how many.
int recoverLeased(QSqlDatabase &db);

/// Startup, once per import: an unfinished one that an earlier version queued with a blacklist and
/// a query like `{cat ~ -gore}` starts at the first page again. Its search now sends more terms,
/// so the results it has yet to read moved to earlier pages. Returns how many started over.
int restartChangedWalks(QSqlDatabase &db);

/// Whether the row's destination or source album is gone (its deletion may still be undone).
bool albumMissing(QSqlDatabase &db, const ImportRow &row);
/// The error of an import that failed for it (core::importFailure words it).
inline const QString kAlbumMissing = QStringLiteral("album was not found");
/// `error` when it is a message the import service wrote for the owner: one that names the import's
/// booru and says why it can't be asked. Empty for the codes core::importFailure words and for any
/// other text (a legacy library's), which is never shown.
QString ownerMessage(const QString &error);

/// Claims the oldest queued import (leased, lease persisted). Rows whose album vanished are
/// failed on the way (`failed` is set when one was). Nullopt when nothing is queued or the claim
/// could not be stored (then `hasQueued` still says so).
std::optional<ImportRow> claimNext(QSqlDatabase &db, qint64 now, bool &failed);
bool hasQueued(QSqlDatabase &db);

QString importState(QSqlDatabase &db, const QString &id);
/// Fails the claimed import `id`. False when that could not be stored (a full disk): it is still
/// claimed then. One that was paused, cancelled or removed meanwhile stays as it is.
bool markFailed(QSqlDatabase &db, const QString &id, const QString &error, qint64 now);

/// The applied search stored on a row (nullopt when unreadable).
std::optional<collection::AppliedSearch> storedApplied(const ImportRow &row);
QSet<QString> excludedSet(const ImportRow &row);
/// Upstream `tags` for a remote page: query, rating, window, sort and media tags, then the
/// `-term`s of the stored blacklist (core::upstreamTerms; the query and the rating filter win).
/// Rating terms are sent too, except when the import is `generalOnly`: then rating:general
/// replaces them.
QString upstreamTags(const ImportRow &row, const collection::AppliedSearch &applied);

/// A remote page on a booru other than Gelbooru: the stored search through
/// boorusearch::booruSearch (with the safe-workspace rewrite when `generalOnly`) for `profile`,
/// then the window, sort and media terms. Its `ratings` and `excluded` are what each reply is
/// checked against (boorusearch::requestedPosts). Kind Unsupported when the query can't be
/// written for the booru.
boorusearch::BooruSearch booruUpstream(const ImportRow &row,
                                       const collection::AppliedSearch &applied,
                                       const core::BooruProfile &profile);

/// Gelbooru media terms for the view's media filter (`Images`, `Animated images`, `Videos`).
QString mediaTag(const QStringList &selected);

/// What applying a page did, for events and file cleanup after the commit.
struct PageEffects {
    int added = 0; ///< Memberships added or removed (per operation) by this page.
    QStringList releasedPaths;
};

/// Adds or removes one post for the import's destination. Returns 1 when something changed.
/// `itemId` is set for local sources. A remote post is removed as its heart shows it: matched by
/// `(source, remoteId)`, else the same file from another booru in the destination. All removals of
/// one import share one hold, with the import's id.
int applyPost(QSqlDatabase &db, const ImportRow &row, const library::PostMetadata &metadata,
              const QString &itemId, qint64 now, std::optional<qint64> favoritedAt,
              PageEffects *effects);

struct PageCommit {
    int added = 0;
    int examined = 0;
    std::optional<qint64> total; ///< Unset keeps the stored total.
    bool done = false;
    QString phase;    ///< Empty keeps the stored phase.
    bool bump = true; ///< Advance `page_cursor`.
};
/// Records a processed page when the row can still take it (state leased or paused, cursor
/// unchanged). A paused row stays paused. False when nothing was written.
bool commitPage(QSqlDatabase &db, const ImportRow &row, const PageCommit &commit, qint64 now);

/// Whether a page may be applied: the row is leased or paused and still at `row.pageCursor`.
bool canApply(QSqlDatabase &db, const ImportRow &row);

struct ListEntry {
    int position = 0;
    QString postId;
    std::optional<qint64> addedAt;
    QString metadata; ///< JSON text; an empty string marks a post that is gone
    bool fetched = false;
};

void putEntries(QSqlDatabase &db, const QString &importId, int firstPosition,
                const QList<ListEntry> &entries);
int entryCount(QSqlDatabase &db, const QString &importId, const QString &where = {});
QList<ListEntry> pendingDetails(QSqlDatabase &db, const QString &importId, int limit);
/// `withMetadata`: only entries whose post details were fetched (Gelbooru favorites); otherwise any.
QList<ListEntry> unsavedEntries(QSqlDatabase &db, const QString &importId, int limit,
                                bool withMetadata);
void storeEntryMetadata(QSqlDatabase &db, const QString &importId, int position,
                        const QString &metadata);
void markEntrySaved(QSqlDatabase &db, const QString &importId, int position);
/// Forgets the post lists of imports that are gone or finished.
void dropEntries(QSqlDatabase &db);

/// Parses a stored snapshot (or `PostMetadata` JSON) back into metadata.
std::optional<library::PostMetadata> metadataFromJson(const QString &json);

/// Stops a running Gelbooru favorites import and removes the favorites it added.
struct RemovedFavorites {
    int removed = 0;
    int cancelled = 0;
    QStringList releasedPaths;
};
/// With `safe`, only favorites rated General are removed (mutations act on visible content only);
/// the import itself is cancelled either way.
RemovedFavorites removeImportedFavorites(QSqlDatabase &db, qint64 now, bool safe = false);

} // namespace panbooru::backend::jobs
