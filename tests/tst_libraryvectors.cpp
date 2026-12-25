#include <QtTest>

#include "backend/library/itemjson.h"
#include "backend/library/itemstore.h"
#include "backend/library/query.h"
#include "backend/library/search.h"
#include "core/querytokens.h"
#include "backendtestutil.h"
#include "vectorutil.h"

#include <QSqlError>
#include <QSqlQuery>
#include <cmath>

using namespace panbooru::backend;
using namespace panbooru::backend::library;

namespace
{
PostMetadata metadataFrom(const QJsonObject &o)
{
    PostMetadata m;
    m.source = o.value("source").toString();
    m.remoteId = o.value("remoteId").toString();
    for (const QJsonValue &t : o.value("tags").toArray())
        m.tags.append(t.toString());
    m.width = o.value("width").toDouble();
    m.height = o.value("height").toDouble();
    m.fileUrl = o.value("fileUrl").toString();
    m.previewUrl = o.value("previewUrl").toString();
    m.rating = o.value("rating").toString();
    if (o.contains("score") && !o.value("score").isNull())
        m.score = o.value("score").toDouble();
    if (o.contains("fileSize") && !o.value("fileSize").isNull())
        m.fileSize = o.value("fileSize").toDouble();
    if (o.contains("postedAt") && !o.value("postedAt").isNull())
        m.postedAt = o.value("postedAt").toDouble();
    return m;
}

/// Native extensions diverge from the legacy matcher, which explained grouping, `score:` and `id:`
/// as unsupported and had no wildcards or parentheses in tags: vector cases that use OR groups (`{a ~ b}`, `~a`), `*`,
/// or a meta-tag local search now applies are skipped (tst_localquery covers them), and the
/// unsupported-operator explanation names the new syntax.
bool usesNativeSyntax(const QString &query)
{
    if (query.contains(u'{') || query.contains(u'}') || query.contains(u'~') || query.contains(u'*'))
        return true;
    for (const QString &token : splitQuery(query)) {
        const QString name = token.startsWith(u'-') ? token.mid(1) : token;
        if (name.contains(u'(') && !panbooru::core::isGroupingTerm(name)) // a tag's name
            return true;
        const qsizetype colon = name.indexOf(u':');
        if (colon > 0 && panbooru::core::isLocalQueryMetaKey(QStringView(name).left(colon)))
            return true;
    }
    return false;
}

QString expectedExplanation(const QJsonValue &legacy)
{
    return legacy.toString().isEmpty() ? QString() : unsupportedExplanation();
}

/// The TypeScript orders Newest and Oldest by remote id only; here the upload date
/// (`saved_items.posted_at`) comes first, since ids of different boorus are not comparable. The
/// vector order stably re-sorted by upload date (unknown last for Newest, first for Oldest) is the
/// native one: equal dates keep the id order. Other sorts are returned as they are.
QJsonArray byUploadDate(QJsonArray posts, const QString &sort,
                        const QHash<QString, QVariant> &postedAt)
{
    if (sort != QLatin1String("Newest") && sort != QLatin1String("Oldest"))
        return posts;
    const bool newest = sort == QLatin1String("Newest");
    QList<QJsonValue> list(posts.begin(), posts.end());
    const auto date = [&](const QJsonValue &v) {
        return postedAt.value(v.isString() ? v.toString() : v.toObject().value("id").toString());
    };
    std::stable_sort(list.begin(), list.end(), [&](const QJsonValue &a, const QJsonValue &b) {
        const QVariant x = date(a);
        const QVariant y = date(b);
        if (x.isNull() || y.isNull())
            return newest ? !x.isNull() && y.isNull() : x.isNull() && !y.isNull();
        return newest ? x.toLongLong() > y.toLongLong() : x.toLongLong() < y.toLongLong();
    });
    QJsonArray out;
    for (const QJsonValue &v : list)
        out.append(v);
    return out;
}

/// Random has its own order here (tst_collectionrandom), so its cases only tell which posts match:
/// both sides are compared ordered by id. Other sorts are returned as they are.
QJsonArray comparable(const QJsonArray &posts, const QString &sort)
{
    if (sort != QLatin1String("Random"))
        return posts;
    QList<QJsonValue> list(posts.begin(), posts.end());
    const auto id = [](const QJsonValue &v) {
        return v.isString() ? v.toString() : v.toObject().value("id").toString();
    };
    std::sort(list.begin(), list.end(),
              [&](const QJsonValue &a, const QJsonValue &b) { return id(a) < id(b); });
    QJsonArray out;
    for (const QJsonValue &v : std::as_const(list))
        out.append(v);
    return out;
}

QJsonObject stripNative(QJsonObject post)
{
    post.remove("mediaRef"); // native addition; the legacy payload has no such key
    post.remove("blacklisted"); // native (tag blacklist)
    post.remove("blacklistTag");
    return post;
}

/// The legacy posts without `tagList` (each tag's category), which nothing here reads: `tags` has
/// the names, and the app looks categories up where it shows them.
QJsonArray withoutTagLists(const QJsonArray &posts)
{
    QJsonArray out;
    for (const QJsonValue &v : posts) {
        QJsonObject post = v.toObject();
        post.remove("tagList");
        out.append(post);
    }
    return out;
}
} // namespace

/// Golden vectors from the legacy TypeScript (save.ts, query.ts, rating-tags.ts, search.ts).
class TstLibraryVectors : public QObject
{
    Q_OBJECT

private slots:
    void canonicalUrlsAndHashes()
    {
        const QJsonArray cases = vectors::load("library").value("hashes").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &c : cases) {
            const QJsonObject o = c.toObject();
            const PostMetadata m = metadataFrom(o.value("metadata").toObject());
            QCOMPARE(canonicalFileUrl(m.fileUrl), o.value("canonical").toString());
            QVERIFY2(metadataHash(m) == o.value("hash").toString(),
                     qPrintable(QStringLiteral("hash for %1").arg(m.fileUrl)));
        }
    }

    void snapshots()
    {
        const QJsonArray cases = vectors::load("library").value("snapshots").toArray();
        QVERIFY(!cases.isEmpty());
        TestBackend tb;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            for (const QJsonValue &c : cases) {
                const QJsonObject o = c.toObject();
                if (o.value("enrich").toBool()) {
                    const PostMetadata first = metadataFrom(o.value("first").toObject());
                    const PostMetadata second = metadataFrom(o.value("second").toObject());
                    const SaveResult a = saveFavorite(db, first, 1000);
                    const SaveResult b = saveFavorite(db, second, 2000);
                    QCOMPARE(a.itemId == b.itemId, o.value("sameItem").toBool());
                    QSqlQuery q(db);
                    q.prepare("select snapshot from post_snapshots join saved_items on saved_items.snapshot_id = "
                              "post_snapshots.id where saved_items.id = ?");
                    q.addBindValue(a.itemId);
                    QVERIFY(q.exec() && q.next());
                    QCOMPARE(q.value(0).toString(), o.value("snapshot").toString());
                    continue;
                }
                PostMetadata m = metadataFrom(o.value("metadata").toObject());
                const QJsonObject nonFinite = o.value("nonFinite").toObject();
                if (nonFinite.value("score").toBool())
                    m.score = std::nan("");
                if (nonFinite.value("postedAt").toBool())
                    m.postedAt = HUGE_VAL;
                QCOMPARE(snapshotJson(m), o.value("snapshot").toString());
                QCOMPARE(metadataHash(m), o.value("hash").toString());
                const SaveResult r = saveFavorite(db, m, 1000);
                QVERIFY(r.ok);
                QCOMPARE(r.original, o.value("original").toString());
            }
        });
    }

    void ratingTags()
    {
        for (const QJsonValue &c : vectors::load("library").value("ratings").toArray()) {
            const QJsonObject o = c.toObject();
            QCOMPARE(compileRatingTags(vectors::strings(o.value("selected"))), o.value("result").toString());
        }
    }

    void matchSavedPostsMatches()
    {
        const QJsonObject m = vectors::load("library").value("matches").toObject();
        QList<MatchCandidate> posts;
        for (const QJsonValue &p : m.value("posts").toArray()) {
            const QJsonObject o = p.toObject();
            posts.push_back({vectors::strings(o.value("tags")), o.value("rating").toString()});
        }
        const QJsonArray cases = m.value("cases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &c : cases) {
            const QJsonObject o = c.toObject();
            if (usesNativeSyntax(o.value("query").toString()))
                continue;
            const MatchOutcome out =
                matchSavedPosts(posts, o.value("query").toString(), vectors::strings(o.value("ratings")));
            QJsonArray indexes;
            for (int i : out.indexes)
                indexes.append(i);
            const QString what = QStringLiteral("query '%1'").arg(o.value("query").toString());
            QVERIFY2(indexes == o.value("indexes").toArray(), qPrintable(what));
            QCOMPARE(out.explanation, expectedExplanation(o.value("explanation")));
        }
    }

    void searchesAndOrders()
    {
        const QJsonObject lib = vectors::load("library");
        TestBackend tb;
        // Rebuild the corpus the exporter used, with its fixed item ids.
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            int n = 0;
            for (const QJsonValue &v : lib.value("corpus").toArray()) {
                const QJsonObject c = v.toObject();
                PostMetadata m;
                m.remoteId = c.value("remoteId").toString();
                m.tags = vectors::strings(c.value("tags"));
                m.width = c.value("width").toDouble();
                m.height = c.value("height").toDouble();
                m.fileUrl = QStringLiteral("https://img4.gelbooru.com/images/aa/bb/") + c.value("file").toString();
                m.rating = c.value("rating").toString();
                if (!c.value("score").isNull())
                    m.score = c.value("score").toDouble();
                if (!c.value("fileSize").isNull())
                    m.fileSize = c.value("fileSize").toDouble();
                if (!c.value("postedAt").isNull())
                    m.postedAt = c.value("postedAt").toDouble();
                const SaveResult r = saveFavorite(db, m, 1000 + n, 5000 + n * 10);
                QVERIFY(r.ok);
                const QString id = c.value("id").toString();
                const auto exec = [&](const QString &sql, const QVariantList &args) {
                    QSqlQuery q(db);
                    q.prepare(sql);
                    for (const QVariant &a : args)
                        q.addBindValue(a);
                    QVERIFY2(q.exec(), qPrintable(q.lastError().text()));
                };
                exec("pragma foreign_keys = off", {});
                exec("update saved_items set id = ? where id = ?", {id, r.itemId});
                exec("update post_snapshots set item_id = ? where item_id = ?", {id, r.itemId});
                exec("update favorites set item_id = ? where item_id = ?", {id, r.itemId});
                exec("update jobs set item_id = ?, dedup_key = ? where item_id = ?",
                     {id, "original:" + id, r.itemId});
                exec("pragma foreign_keys = on", {});
                const QString state = c.value("mediaState").toString();
                if (!state.isEmpty()) {
                    exec("insert into media_objects (id, content_hash, relative_path, mime, byte_size, verified_at, state) "
                         "values (?, ?, ?, 'image/png', 1, 1, ?)",
                         {"m-" + id, "h-" + id, "media/originals/" + id, state});
                    exec("update saved_items set media_id = ? where id = ?", {"m-" + id, id});
                }
                if (!c.value("jobError").isNull())
                    exec("update jobs set state = 'failed', error = ? where item_id = ?",
                         {c.value("jobError").toString(), id});
                ++n;
            }
            const QJsonObject cats = lib.value("categories").toObject();
            for (auto it = cats.begin(); it != cats.end(); ++it) {
                QSqlQuery q(db);
                q.prepare("insert or ignore into source_tags (source, name, category, fetched_at, count) "
                          "values ('gelbooru', ?, ?, 1, 0)");
                q.addBindValue(it.key());
                q.addBindValue(it.value().toString());
                QVERIFY(q.exec());
            }
            QVERIFY(QSqlQuery(db).exec("insert into albums (id, name, created_at, updated_at) values "
                                       "('album-1', 'One', 1, 1), ('album-2', 'Two', 2, 2)"));
            const QList<QPair<QString, int>> members = {{"item-c", 100}, {"item-a", 200}, {"item-e", 300}, {"item-g", 400}};
            for (const auto &[id, at] : members) {
                QSqlQuery q(db);
                q.prepare("insert into album_items (album_id, item_id, added_at) values ('album-1', ?, ?)");
                q.addBindValue(id);
                q.addBindValue(at);
                QVERIFY(q.exec());
            }

            QHash<QString, QVariant> postedAt; // item id -> saved_items.posted_at
            {
                QSqlQuery q(db);
                QVERIFY(q.exec("select id, posted_at from saved_items"));
                while (q.next())
                    postedAt.insert(q.value(0).toString(), q.value(1));
            }

            const QJsonArray searches = lib.value("searches").toArray();
            QVERIFY(searches.size() > 100);
            for (const QJsonValue &v : searches) {
                const QJsonObject c = v.toObject();
                if (usesNativeSyntax(c.value("query").toString()))
                    continue;
                SearchSpec spec;
                spec.scope = c.value("scope").toString() == "album" ? SearchSpec::Scope::Album
                                                                    : SearchSpec::Scope::Favorites;
                spec.albumId = c.value("albumId").toString();
                spec.query = c.value("query").toString();
                spec.ratings = vectors::strings(c.value("ratings"));
                spec.sort = c.value("sort").toString();
                const SearchResult result = searchItems(db, spec);
                QJsonArray actual;
                for (const QJsonValue &p : presentItems(result.rows))
                    actual.append(stripNative(p.toObject()));
                actual = comparable(actual, spec.sort);
                const QString what = QStringLiteral("%1 sort=%2 q='%3' ratings=%4")
                                         .arg(c.value("scope").toString(), spec.sort, spec.query, spec.ratings.join(','));
                const QJsonArray expected =
                    comparable(byUploadDate(withoutTagLists(c.value("posts").toArray()), spec.sort,
                                            postedAt),
                               spec.sort);
                QVERIFY2(actual == expected,
                         qPrintable(what + "\nactual:   " +
                                    QJsonDocument(actual).toJson(QJsonDocument::Compact) +
                                    "\nexpected: " +
                                    QJsonDocument(expected).toJson(QJsonDocument::Compact)));
                QCOMPARE(result.explanation, expectedExplanation(c.value("explanation")));
            }

            for (const QJsonValue &v : lib.value("suggestions").toArray()) {
                const QJsonObject c = v.toObject();
                const bool album = c.value("scope").toString() == "album";
                QJsonArray actual;
                for (const TagSuggestion &s : suggestTags(db, album ? SearchSpec::Scope::Album : SearchSpec::Scope::Favorites,
                                                          c.value("albumId").toString(), c.value("pattern").toString()))
                    actual.append(QJsonObject{{"name", s.name}, {"count", s.count}});
                QVERIFY2(actual == c.value("suggestions").toArray(),
                         qPrintable("pattern '" + c.value("pattern").toString() + "'"));
            }

            const QJsonArray orders = lib.value("orders").toArray();
            QVERIFY(!orders.isEmpty());
            for (const QJsonValue &v : orders) {
                const QJsonObject c = v.toObject();
                if (usesNativeSyntax(c.value("query").toString()))
                    continue;
                SearchSpec spec;
                spec.scope = c.value("scope").toString() == "album" ? SearchSpec::Scope::Album
                                                                    : SearchSpec::Scope::Favorites;
                if (spec.scope == SearchSpec::Scope::Album)
                    spec.albumId = "album-1";
                spec.sort = c.value("sort").toString();
                spec.seed = qint64(c.value("seed").toDouble());
                QJsonArray ids;
                for (const SavedRow &row : searchItems(db, spec).rows)
                    ids.append(row.id);
                QCOMPARE(vectors::strings(comparable(ids, spec.sort)),
                         vectors::strings(comparable(
                             byUploadDate(c.value("ids").toArray(), spec.sort, postedAt), spec.sort)));
            }
        });
    }
};

QTEST_MAIN(TstLibraryVectors)
#include "tst_libraryvectors.moc"
