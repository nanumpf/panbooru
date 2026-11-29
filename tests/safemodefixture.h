#pragma once

// Shared fixture for the safe-mode backend tests (docs/SAFE-MODE-PLAN.md section 8): a library
// with items of every rating, marked and unmarked albums, favorites and saved searches.

#include "backend/backend.h"
#include "backend/media/mediaref.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QUrl>
#include <QUuid>

namespace safefx
{
using namespace panbooru::backend;

inline void sql(Backend &b, const QString &statement, const QVariantList &binds = {})
{
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(statement);
        for (const QVariant &v : binds)
            q.addBindValue(v);
        if (!q.exec())
            qFatal("fixture sql failed: %s (%s)", qPrintable(q.lastError().text()),
                   qPrintable(statement));
    });
}

inline QVariant scalar(Backend &b, const QString &statement, const QVariantList &binds = {})
{
    QVariant out;
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(statement);
        for (const QVariant &v : binds)
            q.addBindValue(v);
        if (q.exec() && q.next())
            out = q.value(0);
    });
    return out;
}

inline Result call(Backend &b, const QString &method, const QString &path,
                   const QJsonValue &body = QJsonValue::Undefined)
{
    return b.router().call(method, path, body);
}

struct Item {
    QString id;
    QString remoteId;
    QString rating;
    QString tag; ///< a tag only this item carries
    QString fileUrl;
};

/// A saved item with a snapshot of the given rating (`rating` may be empty: then the snapshot has
/// no rating key at all when `omitRating`). `savedAt` orders favorites (newest first).
inline Item seedItem(Backend &b, const QString &rating, const QString &remoteId, qint64 savedAt,
                     bool favorite = true, bool omitRating = false)
{
    Item it;
    it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    it.remoteId = remoteId;
    it.rating = rating;
    it.tag = QStringLiteral("only_%1_tag%2").arg(rating.isEmpty() ? "unrated" : rating, remoteId);
    it.fileUrl = QStringLiteral("https://img3.gelbooru.com/images/aa/bb/%1.png").arg(remoteId);
    QJsonObject snap{{"source", "gelbooru"},
                     {"remoteId", remoteId},
                     {"tags", QJsonArray{"shared_tag", it.tag}},
                     {"width", 400},
                     {"height", 300},
                     {"score", 1},
                     {"fileUrl", it.fileUrl}};
    if (!omitRating)
        snap.insert("rating", rating);
    sql(b,
        "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, source, "
        "remote_id, retention_state) values (?, ?, 1, ?, ?, 'gelbooru', ?, 'kept')",
        {it.id, "mh-" + it.id, savedAt, it.id + "-s", remoteId});
    sql(b,
        "insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) values "
        "(?, ?, ?, 'gelbooru', ?, 1)",
        {it.id + "-s", it.id, QString::fromUtf8(QJsonDocument(snap).toJson(QJsonDocument::Compact)),
         remoteId});
    if (favorite)
        sql(b, "insert into favorites (item_id, favorited_at) values (?, ?)", {it.id, savedAt});
    return it;
}

inline QString createAlbum(Backend &b, const QString &name)
{
    const Result r = call(b, "POST", "/api/library/albums", QJsonObject{{"name", name}});
    if (!r.ok)
        qFatal("createAlbum failed: %s", qPrintable(r.message));
    return r.data.toObject().value("id").toString();
}

inline void addToAlbum(Backend &b, const QString &albumId, const QString &itemId)
{
    const Result r = call(b, "POST", "/api/library/albums/" + albumId + "/items",
                          QJsonObject{{"itemId", itemId}});
    if (!r.ok)
        qFatal("addToAlbum failed: %s", qPrintable(r.message));
}

inline void markAlbum(Backend &b, const QString &albumId, bool show)
{
    const Result r = call(b, "POST", "/api/library/albums/" + albumId + "/show-in-safe-mode",
                          QJsonObject{{"showInSafeMode", show}});
    if (!r.ok)
        qFatal("markAlbum failed: %s", qPrintable(r.message));
}

inline QJsonArray slots4(const QString &a, const QString &b = {}, const QString &c = {},
                         const QString &d = {})
{
    QJsonArray out;
    for (const QString &s : {a, b, c, d})
        out.append(s.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(s));
    return out;
}

/// The whole library of the route sweep and most library tests.
struct Library {
    // Items. g1/g2 are General; the rest are not.
    Item g1, g2, gCaps, s, q, e, blank, missing;
    QList<Item> safeItems() const { return {g1, g2, gCaps}; }
    QList<Item> unsafeItems() const { return {s, q, e, blank, missing}; }
    QList<Item> all() const { return safeItems() + unsafeItems(); }

    QString marked;        ///< marked, members g1, e, q; pinned; manual cover [e, g1, q, -]
    QString markedEmpty;   ///< marked, only unsafe members (e)
    QString markedSecond;  ///< marked, pinned, no members
    QString unmarked;      ///< unmarked, members g1, s; pinned and with a cover of g1
    QString unmarkedOpen;  ///< unmarked, temporary open, member g2
    QString unmarkedEmpty; ///< unmarked, no members
    QStringList markedAlbums() const { return {marked, markedEmpty, markedSecond}; }
    QStringList unmarkedAlbums() const { return {unmarked, unmarkedOpen, unmarkedEmpty}; }

    // Saved searches. Remote post ids that are not library items.
    QString remoteSafeA = "99000000101", remoteSafeB = "99000000102";
    QString remoteUnsafeA = "99000000201", remoteUnsafeB = "99000000202";
    QString savedSafeCover;   ///< cover of remembered-General remote posts
    QString savedUnsafeCover; ///< cover with an unsafe remote post
    QString savedItemCover;   ///< cover of General library items
    QString savedMixedItems;  ///< cover with an unsafe library item
    QString savedPlain;       ///< no cover
};

/// Builds the library with safe mode off (the caller turns it on).
inline Library buildLibrary(Backend &b)
{
    Library L;
    qint64 t = 1'000;
    L.g1 = seedItem(b, "general", "99000000001", t += 10);
    L.g2 = seedItem(b, "general", "99000000002", t += 10);
    L.gCaps = seedItem(b, " General ", "99000000003", t += 10);
    L.s = seedItem(b, "sensitive", "99000000004", t += 10);
    L.q = seedItem(b, "questionable", "99000000005", t += 10);
    L.e = seedItem(b, "explicit", "99000000006", t += 10);
    L.blank = seedItem(b, "", "99000000007", t += 10);
    L.missing = seedItem(b, "", "99000000008", t += 10, true, /*omitRating*/ true);

    L.marked = createAlbum(b, "Marked");
    L.markedEmpty = createAlbum(b, "Marked empty");
    L.markedSecond = createAlbum(b, "Marked second");
    L.unmarked = createAlbum(b, "Unmarked");
    L.unmarkedOpen = createAlbum(b, "Unmarked open");
    L.unmarkedEmpty = createAlbum(b, "Unmarked empty");
    for (const QString &id : L.markedAlbums())
        markAlbum(b, id, true);
    for (const QString &id : {L.g1.id, L.e.id, L.q.id})
        addToAlbum(b, L.marked, id);
    addToAlbum(b, L.markedEmpty, L.e.id);
    addToAlbum(b, L.unmarked, L.g1.id);
    addToAlbum(b, L.unmarked, L.s.id);
    addToAlbum(b, L.unmarkedOpen, L.g2.id);
    // Pinned (in this order): unmarked, marked, markedSecond. A pin goes to the top.
    for (const QString &id : {L.markedSecond, L.marked, L.unmarked})
        if (!call(b, "POST", "/api/library/albums/" + id + "/pin", QJsonObject{{"pinned", true}}).ok)
            qFatal("pin failed");
    if (!call(b, "POST", "/api/library/albums/" + L.unmarkedOpen + "/open", QJsonObject{}).ok)
        qFatal("open failed");
    if (!call(b, "PUT", "/api/library/albums/" + L.marked + "/cover",
              QJsonObject{{"slots", slots4(L.e.id, L.g1.id, L.q.id)}})
             .ok)
        qFatal("album cover failed");
    if (!call(b, "PUT", "/api/library/albums/" + L.unmarked + "/cover",
              QJsonObject{{"slots", slots4(L.g1.id)}})
             .ok)
        qFatal("unmarked cover failed");

    // The source service handed these out with their ratings.
    b.ratings().rememberPost(L.remoteSafeA, "general");
    b.ratings().rememberPost(L.remoteSafeB, "general");
    b.ratings().rememberPost(L.remoteUnsafeA, "explicit");
    // remoteUnsafeB was never seen: unknown, so unsafe.

    const auto saved = [&](const QString &query) {
        const Result r = call(b, "POST", "/api/library/saved-searches",
                              QJsonObject{{"query", query},
                                          {"rating", QJsonArray()},
                                          {"media", QJsonArray()},
                                          {"sort", "Newest"},
                                          {"postedFrom", ""},
                                          {"postedTo", ""}});
        if (!r.ok)
            qFatal("saved search failed: %s", qPrintable(r.message));
        return r.data.toObject().value("id").toString();
    };
    const auto cover = [&](const QString &id, const QJsonArray &cells) {
        const Result r = call(b, "PUT", "/api/library/saved-searches/" + id + "/cover",
                              QJsonObject{{"slots", cells}});
        if (!r.ok)
            qFatal("saved cover failed: %s", qPrintable(r.message));
    };
    L.savedSafeCover = saved("cat");
    cover(L.savedSafeCover, slots4(L.remoteSafeA, L.remoteSafeB));
    L.savedUnsafeCover = saved("dog");
    cover(L.savedUnsafeCover, slots4(L.remoteSafeA, L.remoteUnsafeA, L.remoteUnsafeB));
    L.savedItemCover = saved("bird");
    cover(L.savedItemCover, slots4(L.g1.id, L.g2.id));
    L.savedMixedItems = saved("fish");
    cover(L.savedMixedItems, slots4(L.g1.id, L.e.id));
    L.savedPlain = saved("rating:explicit");
    return L;
}

inline QString jsonText(const Result &r)
{
    QJsonObject o{{"data", r.data}, {"code", r.code}, {"message", r.message}, {"extra", QJsonValue(r.extra)}};
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

inline QStringList ids(const QJsonArray &array, const char *key = "id")
{
    QStringList out;
    for (const QJsonValue &v : array)
        out.append(v.isString() ? v.toString() : v.toObject().value(QLatin1String(key)).toString());
    return out;
}

} // namespace safefx
