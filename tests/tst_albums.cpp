#include <QtTest>

#include "backend/library/albumservice.h"
#include "backendtestutil.h"

#include <QImage>
#include <QSignalSpy>
#include <QSqlError>
#include <QSqlQuery>

using namespace panbooru::backend;

class TstAlbums : public QObject
{
    Q_OBJECT

    static QJsonObject data(const Result &r) { return r.data.toObject(); }

    static void sql(TestBackend &t, const QString &statement, const QVariantList &binds = {})
    {
        t.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(statement);
            for (const QVariant &b : binds)
                q.addBindValue(b);
            if (!q.exec())
                qWarning("test sql failed: %s", qPrintable(q.lastError().text()));
        });
    }

    static QVariant scalar(TestBackend &t, const QString &statement, const QVariantList &binds = {})
    {
        QVariant out;
        t.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(statement);
            for (const QVariant &b : binds)
                q.addBindValue(b);
            if (q.exec() && q.next())
                out = q.value(0);
        });
        return out;
    }

    /// A saved item with a snapshot; `imagePath` (relative to the data root) makes it a ready original.
    static void addItem(TestBackend &t, const QString &id, const QString &remoteId,
                        const QString &tags, const QString &imagePath = {})
    {
        QString media;
        if (!imagePath.isEmpty()) {
            media = "media-" + id;
            sql(t, "insert into media_objects (id, content_hash, relative_path, state) values "
                   "(?, ?, ?, 'ready')",
                {media, "hash-" + id, imagePath});
        }
        sql(t, "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
               "source, remote_id, media_id, retention_state) values (?, ?, 1, 1, ?, 'gelbooru', ?, "
               "?, 'kept')",
            {id, "mh-" + id, "snap-" + id, remoteId,
             media.isEmpty() ? QVariant(QMetaType::fromType<QString>()) : QVariant(media)});
        const QString snapshot =
            QStringLiteral("{\"remoteId\":\"%3\",\"tags\":[\"%1\"],\"width\":10,\"height\":20,"
                           "\"fileUrl\":\"https://img.example/a/%2.jpg\",\"rating\":\"general\","
                           "\"score\":3}")
                .arg(tags.split(' ').join("\",\""), id, remoteId);
        sql(t, "insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) "
               "values (?, ?, ?, 'gelbooru', ?, 1)",
            {"snap-" + id, id, snapshot, remoteId});
    }

    static QString createAlbum(TestBackend &t, const QString &name)
    {
        const Result r = t.call("POST", "/api/library/albums", QJsonObject{{"name", name}});
        return data(r).value("id").toString();
    }

private slots:
    void albumLifecycle()
    {
        TestBackend t;
        QSignalSpy changed(t.backend.get(), &Backend::changed);
        QVERIFY(!t.call("POST", "/api/library/albums", QJsonObject{{"name", "  "}}).ok);
        QCOMPARE(t.call("POST", "/api/library/albums", QJsonObject{{"name", QString(81, 'x')}}).status,
                 400);
        const Result created = t.call("POST", "/api/library/albums", QJsonObject{{"name", " One "}});
        QVERIFY(created.ok);
        const QString id = data(created).value("id").toString();
        QCOMPARE(data(created).value("name").toString(), QString("One"));
        QCOMPARE(data(created).value("itemCount").toInt(), 0);
        QVERIFY(data(created).value("pinOrder").isNull());
        const QJsonObject cover = data(created).value("cover").toObject();
        QCOMPARE(cover.value("fallback").toString(), QString("first-items"));
        QCOMPARE(cover.value("fallbackSource").toString(), QString("album-membership"));
        QCOMPARE(cover.value("slots").toArray().size(), 4);
        QVERIFY(changed.count() >= 1);
        QCOMPARE(changed.first().first().toString(), QString("albums"));

        QCOMPARE(data(t.call("GET", "/api/library/albums/" + id)).value("name").toString(),
                 QString("One"));
        QCOMPARE(t.call("GET", "/api/library/albums/nope").status, 404);

        const Result renamed =
            t.call("POST", "/api/library/albums/" + id + "/name", QJsonObject{{"name", "Two"}});
        QCOMPARE(data(renamed).value("name").toString(), QString("Two"));
        QCOMPARE(t.call("POST", "/api/library/albums/" + id + "/name", QJsonObject{{"name", ""}})
                     .status,
                 400);
        QCOMPARE(t.call("POST", "/api/library/albums/nope/name", QJsonObject{{"name", "x"}}).status,
                 404);

        const QJsonObject list = data(t.call("GET", "/api/library/albums"));
        QCOMPARE(list.value("albums").toArray().size(), 1);
        QVERIFY(list.value("albumSidebar").toObject().value("pinned").toArray().isEmpty());

        QVERIFY(t.call("DELETE", "/api/library/albums/" + id).ok);
        QCOMPARE(t.call("DELETE", "/api/library/albums/" + id).status, 404);
        QCOMPARE(t.call("DELETE", "/api/library/albums/" + id).message,
                 QString("Album was not found"));
    }

    void pinOpenAndSidebar()
    {
        TestBackend t;
        const QString a = createAlbum(t, "A");
        const QString b = createAlbum(t, "B");
        const QString c = createAlbum(t, "C");
        const auto pin = [&](const QString &id, const QJsonObject &body) {
            return data(t.call("POST", "/api/library/albums/" + id + "/pin", body));
        };
        QCOMPARE(t.call("POST", "/api/library/albums/" + a + "/pin", QJsonObject{}).status, 400);
        QCOMPARE(t.call("POST", "/api/library/albums/" + a + "/pin",
                        QJsonObject{{"pinned", true}, {"position", 1.5}})
                     .status,
                 400);
        pin(a, {{"pinned", true}});
        pin(b, {{"pinned", true}});
        QJsonObject placed = pin(c, {{"pinned", true}, {"position", 1}});
        QStringList pinned;
        for (const QJsonValue &v : placed.value("albumSidebar").toObject().value("pinned").toArray())
            pinned << v.toString();
        QCOMPARE(pinned, (QStringList{b, c, a}));
        QCOMPARE(placed.value("album").toObject().value("pinOrder").toInt(), 1);

        // Unpin and keep it open: order closes up, album becomes temporary.
        placed = pin(b, {{"pinned", false}, {"keepOpen", true}});
        QVERIFY(placed.value("album").toObject().value("temporary").toBool());
        QCOMPARE(placed.value("albumSidebar").toObject().value("temporary").toArray().size(), 1);
        QCOMPARE(scalar(t, "select pin_order from albums where id = ?", {c}).toInt(), 0);
        QCOMPARE(scalar(t, "select pin_order from albums where id = ?", {a}).toInt(), 1);

        // open/close of an unpinned album
        QVERIFY(data(t.call("POST", "/api/library/albums/" + c + "/open")).isEmpty() == false);
        QCOMPARE(scalar(t, "select temporary_open from albums where id = ?", {c}).toInt(), 0);
        const QJsonObject unpinned = pin(c, {{"pinned", false}});
        QVERIFY(!unpinned.value("album").toObject().value("pinned").toBool());
        const QJsonObject opened = data(t.call("POST", "/api/library/albums/" + c + "/open"));
        QVERIFY(opened.value("album").toObject().value("temporary").toBool());
        const QJsonObject closed = data(t.call("DELETE", "/api/library/albums/" + c + "/open"));
        QVERIFY(!closed.value("album").toObject().value("temporary").toBool());
        QCOMPARE(t.call("POST", "/api/library/albums/nope/open").status, 404);
    }

    void membershipRemovalAndCover()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Pics");
        addItem(t, "item1", "100", "cat sky");
        addItem(t, "item2", "101", "cat sea");
        QCOMPARE(t.call("POST", "/api/library/albums/" + album + "/items",
                        QJsonObject{{"remoteId", "1"}})
                     .status,
                 400);
        QCOMPARE(t.call("POST", "/api/library/albums/nope/items", QJsonObject{{"itemId", "item1"}})
                     .status,
                 404);
        const Result added = t.call("POST", "/api/library/albums/" + album + "/items",
                                    QJsonObject{{"itemId", "item1"}});
        QVERIFY(added.ok);
        QCOMPARE(data(added).value("membership").toString(), QString("album"));
        QVERIFY(t.call("POST", "/api/library/albums/" + album + "/items",
                       QJsonObject{{"itemId", "item2"}})
                    .ok);
        QCOMPARE(data(t.call("GET", "/api/library/albums/" + album)).value("itemCount").toInt(), 2);

        const QJsonObject members =
            data(t.call("GET", "/api/library/albums/membership?remoteId=100"));
        QCOMPARE(members.value("memberships").toArray().size(), 1);
        QCOMPARE(members.value("memberships").toArray()[0].toObject().value("itemId").toString(),
                 QString("item1"));
        QVERIFY(!t.call("GET", "/api/library/albums/membership").ok);
        const QJsonObject lookup = data(t.call(
            "GET", "/api/library/album-lookup?albumId=" + album + "&remoteId=100&remoteId=999"));
        QCOMPARE(lookup.value("members").toArray().size(), 1);

        const QJsonObject sugg = data(
            t.call("GET", "/api/library/albums/" + album + "/suggestions?pattern=ca"));
        QCOMPARE(sugg.value("suggestions").toArray()[0].toObject().value("name").toString(),
                 QString("cat sky").split(' ').first());
        QCOMPARE(sugg.value("suggestions").toArray()[0].toObject().value("count").toInt(), 2);

        // cover
        QCOMPARE(t.call("PUT", "/api/library/albums/" + album + "/cover",
                        QJsonObject{{"slots", QJsonArray{QJsonValue::Null, QJsonValue::Null,
                                                         QJsonValue::Null, QJsonValue::Null}}})
                     .status,
                 400);
        QCOMPARE(t.call("PUT", "/api/library/albums/" + album + "/cover",
                        QJsonObject{{"slots", QJsonArray{"stranger", QJsonValue::Null,
                                                         QJsonValue::Null, QJsonValue::Null}}})
                     .message,
                 QString("Cover image is not in this album"));
        const Result cover = t.call("PUT", "/api/library/albums/" + album + "/cover",
                                    QJsonObject{{"slots", QJsonArray{"item2", "item1",
                                                                     QJsonValue::Null,
                                                                     QJsonValue::Null}}});
        QVERIFY(cover.ok);
        const QJsonObject coverObject = data(cover).value("cover").toObject();
        QVERIFY(coverObject.value("saved").toBool());
        QVERIFY(coverObject.value("fallback").isNull());
        const QJsonObject face = coverObject.value("slots").toArray()[0].toObject();
        QCOMPARE(face.value("itemId").toString(), QString("item2"));
        QVERIFY(face.value("available").toBool());
        QCOMPARE(face.value("src").toString(), QString("/api/library/originals/item2"));

        // remove one membership: undoable action rows
        QVERIFY(t.call("DELETE", "/api/library/albums/" + album + "/items/item1").ok);
        QCOMPARE(t.call("DELETE", "/api/library/albums/" + album + "/items/item1").status, 404);
        QCOMPARE(scalar(t, "select count(*) from removal_actions").toInt(), 1);
        QCOMPARE(scalar(t, "select count(*) from removal_memberships where kind = 'album' and "
                           "album_id = ? and item_id = 'item1'",
                        {album})
                     .toInt(),
                 1);
        // the held item is not retained by anything but the hold: its row was released
        const QJsonObject page = data(t.call("PAGEDATA", "/albums"));
        QVERIFY(!page.value("layout").toObject().value("removalId").toString().isEmpty());
    }

    void deleteReleasesOrphans()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Gone");
        addItem(t, "solo", "1", "x");
        addItem(t, "shared", "2", "x");
        sql(t, "insert into album_items (album_id, item_id, added_at) values (?, 'solo', 1)", {album});
        sql(t, "insert into album_items (album_id, item_id, added_at) values (?, 'shared', 1)",
            {album});
        sql(t, "insert into favorites (item_id, favorited_at) values ('shared', 1)");
        QVERIFY(t.call("DELETE", "/api/library/albums/" + album).ok);
        QCOMPARE(scalar(t, "select count(*) from saved_items where id = 'solo'").toInt(), 0);
        QCOMPARE(scalar(t, "select count(*) from saved_items where id = 'shared'").toInt(), 1);
        QCOMPARE(scalar(t, "select count(*) from album_items").toInt(), 0);
    }

    void savedSearches()
    {
        TestBackend t;
        QSignalSpy changed(t.backend.get(), &Backend::changed);
        const QJsonObject body{{"query", " cat "}, {"type", "Artist"}, {"name", "Cats"}};
        const Result created = t.call("POST", "/api/library/saved-searches", body);
        QVERIFY2(created.ok, qPrintable(QString::number(created.status) + created.message));
        const QJsonObject s = data(created);
        QCOMPARE(s.value("query").toString(), QString("cat"));
        QCOMPARE(s.value("type").toString(), QString("artist"));
        QCOMPARE(s.value("bookmarkLabel").toString(), QString("Save artist"));
        QCOMPARE(s.value("rating").toArray().size(), 4);
        QCOMPARE(s.value("exploration").toObject().value("action").toString(), QString("new-view"));
        QCOMPARE(s.value("cover").toObject().value("fallbackSource").toString(),
                 QString("applied-query"));
        const QString id = s.value("id").toString();

        const Result conflict = t.call("POST", "/api/library/saved-searches",
                                       QJsonObject{{"query", "cat"}, {"rating", QJsonArray{"General", "Sensitive", "Questionable", "explicit"}}});
        QCOMPARE(conflict.status, 409);
        QCOMPARE(conflict.code, QString("CONFLICT"));
        QCOMPARE(conflict.extra.value("matchId").toString(), id);

        QCOMPARE(t.call("POST", "/api/library/saved-searches", QJsonObject{{"query", 4}}).status,
                 400);
        QCOMPARE(t.call("POST", "/api/library/saved-searches",
                        QJsonObject{{"query", "a"}, {"type", "bogus"}})
                     .status,
                 400);

        const Result matched =
            t.call("POST", "/api/library/saved-searches/match", QJsonObject{{"query", "cat"}});
        QCOMPARE(data(matched).value("id").toString(), id);
        QVERIFY(t.call("POST", "/api/library/saved-searches/match", QJsonObject{{"query", "dog"}})
                    .data.isNull());

        QVERIFY(t.call("POST", "/api/library/saved-searches",
                       QJsonObject{{"query", ""}, {"sort", "oldest"}})
                    .ok);
        QCOMPARE(data(t.call("GET", "/api/library/saved-searches"))
                     .value("savedSearches").toArray().size(),
                 2);
        QCOMPARE(data(t.call("GET", "/api/library/saved-searches?q=CAT&type=artist"))
                     .value("savedSearches").toArray().size(),
                 1);
        QCOMPARE(t.call("GET", "/api/library/saved-searches?type=nope").status, 400);

        const Result renamed = t.call("POST", "/api/library/saved-searches/" + id,
                                      QJsonObject{{"name", "Felines"}, {"type", "character"}});
        QCOMPARE(data(renamed).value("name").toString(), QString("Felines"));
        QCOMPARE(data(renamed).value("type").toString(), QString("character"));
        QCOMPARE(t.call("POST", "/api/library/saved-searches/" + id, QJsonObject{}).status, 400);
        QCOMPARE(data(t.call("POST", "/api/library/saved-searches/" + id + "/open"))
                     .value("exploration").toObject().value("query").toString(),
                 QString("cat"));

        // cover: slot ids are remote ids; no preview, so the face has no src
        QCOMPARE(t.call("PUT", "/api/library/saved-searches/" + id + "/cover",
                        QJsonObject{{"slots", QJsonArray{QJsonValue::Null, QJsonValue::Null,
                                                         QJsonValue::Null, QJsonValue::Null}}})
                     .status,
                 400);
        const Result cover = t.call("PUT", "/api/library/saved-searches/" + id + "/cover",
                                    QJsonObject{{"slots", QJsonArray{"555", QJsonValue::Null,
                                                                     QJsonValue::Null,
                                                                     QJsonValue::Null}}});
        QVERIFY(cover.ok);
        const QJsonObject face =
            data(cover).value("cover").toObject().value("slots").toArray()[0].toObject();
        QCOMPARE(face.value("itemId").toString(), QString("555"));
        QVERIFY(!face.value("available").toBool());
        QVERIFY(face.value("src").isNull());

        QVERIFY(t.call("DELETE", "/api/library/saved-searches/" + id).ok);
        QCOMPARE(t.call("DELETE", "/api/library/saved-searches/" + id).status, 404);
        bool sawSaved = false;
        for (const QList<QVariant> &args : changed)
            sawSaved = sawSaved || args.first().toString() == "saved";
        QVERIFY(sawSaved);
    }

    void pageData()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Page");
        addItem(t, "p1", "10", "cat");
        addItem(t, "p2", "11", "dog");
        sql(t, "insert into album_items (album_id, item_id, added_at) values (?, 'p1', 1), (?, "
               "'p2', 2)",
            {album, album});
        QVERIFY(t.call("POST", "/api/library/saved-searches", QJsonObject{{"query", "x"}}).ok);

        const QJsonObject all = data(t.call("PAGEDATA", "/albums"));
        const QJsonObject layout = all.value("layout").toObject();
        for (const char *key : {"authenticated", "removalId", "albums", "albumSidebar", "savedSearches"})
            QVERIFY2(layout.contains(QLatin1String(key)), key);
        QCOMPARE(layout.value("savedSearches").toArray().size(), 1);
        const QJsonObject pageObject = all.value("page").toObject();
        QCOMPARE(pageObject.value("albumPosts").toObject().value(album).toArray().size(), 2);

        const QJsonObject one = data(t.call("PAGEDATA", "/albums/" + album + "?q=cat&sort=Oldest"));
        const QJsonObject page = one.value("page").toObject();
        QCOMPARE(page.value("posts").toArray().size(), 1);
        QCOMPARE(page.value("query").toString(), QString("cat"));
        QVERIFY(page.value("searched").toBool());
        QCOMPARE(page.value("sort").toString(), QString("Oldest"));
        const QJsonObject post = page.value("posts").toArray()[0].toObject();
        QCOMPARE(post.value("id").toString(), QString("p1"));
        QCOMPARE(post.value("tags").toString(), QString("cat"));
        QCOMPARE(post.value("src").toString(), QString("/api/library/originals/p1"));
        QVERIFY(post.contains("availability"));

        const QJsonObject plain = data(t.call("PAGEDATA", "/albums/" + album)).value("page").toObject();
        QCOMPARE(plain.value("posts").toArray().size(), 2);
        QVERIFY(!plain.value("searched").toBool());
        QCOMPARE(plain.value("sort").toString(), QString("Date added"));

        const Result missing = t.call("PAGEDATA", "/albums/nope");
        QCOMPARE(missing.status, 404);
        QCOMPARE(missing.message, QString("Album was not found"));

        const QJsonObject saved = data(t.call("PAGEDATA", "/saved"));
        QCOMPARE(saved.value("page").toObject().value("savedSearches").toArray().size(), 1);
        QVERIFY(saved.value("layout").toObject().contains("removalId"));
    }

    void automaticCover()
    {
        TestBackend t;
        auto *service = t.backend->service<AlbumService>();
        QVERIFY(service);
        const QString root = t.backend->paths().root;
        QDir().mkpath(root + "/originals");
        const QString album = createAlbum(t, "Auto");
        // five solid-border images: distinct colors, one close to the primary
        const QList<QColor> colors{QColor(10, 10, 10), QColor(12, 10, 10), QColor(200, 0, 0),
                                   QColor(0, 200, 0), QColor(0, 0, 200)};
        for (int i = 0; i < colors.size(); ++i) {
            QImage image(20, 20, QImage::Format_RGB32);
            image.fill(colors[i]);
            const QString rel = QStringLiteral("originals/img%1.png").arg(i);
            QVERIFY(image.save(root + "/" + rel));
            const QString id = QStringLiteral("a%1").arg(i);
            addItem(t, id, QString::number(500 + i), "tag", rel);
            sql(t, "insert into album_items (album_id, item_id, added_at) values (?, ?, ?)",
                {album, id, i + 1});
        }
        QSignalSpy changed(t.backend.get(), &Backend::changed);
        service->refreshAutomaticCover(album);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QCOMPARE(scalar(t, "select cover_primary from albums where id = ?", {album}).toString(),
                 QString("a0"));
        QCOMPARE(scalar(t, "select cover_support_1 from albums where id = ?", {album}).toString(),
                 QString("a1"));
        QVERIFY(!scalar(t, "select cover_support_3 from albums where id = ?", {album}).isNull());
        QCOMPARE(scalar(t, "select cover_auto_stopped from albums where id = ?", {album}).toInt(), 0);
        QCOMPARE(scalar(t, "select cover_saved from albums where id = ?", {album}).toInt(), 0);
        QVERIFY(!changed.isEmpty());
        QVERIFY(QFileInfo::exists(root + "/cover-previews/a0.webp") ||
                QFileInfo::exists(root + "/cover-previews/a0.png"));

        // The album JSON now shows stored slots, not the first-items fallback.
        const QJsonObject json = data(t.call("GET", "/api/library/albums/" + album));
        const QJsonObject cover = json.value("cover").toObject();
        QVERIFY(cover.value("fallback").isNull());
        QCOMPARE(cover.value("slots").toArray()[0].toObject().value("itemId").toString(),
                 QString("a0"));

        // A manual cover locks automatic updates.
        QVERIFY(t.call("PUT", "/api/library/albums/" + album + "/cover",
                       QJsonObject{{"slots", QJsonArray{"a4", QJsonValue::Null, QJsonValue::Null,
                                                        QJsonValue::Null}}})
                    .ok);
        service->refreshAutomaticCover(album);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QCOMPARE(scalar(t, "select cover_primary from albums where id = ?", {album}).toString(),
                 QString("a4"));
    }

    void previewsOutliveMembership()
    {
        TestBackend t;
        auto *service = t.backend->service<AlbumService>();
        const QString root = t.backend->paths().root;
        QDir().mkpath(root + "/originals");
        const QString album = createAlbum(t, "Keep");
        QImage image(200, 100, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(root + "/originals/k.png"));
        addItem(t, "k1", "1", "x", "originals/k.png");
        QVERIFY(t.call("POST", "/api/library/albums/" + album + "/items",
                       QJsonObject{{"itemId", "k1"}})
                    .ok);
        QVERIFY(t.call("PUT", "/api/library/albums/" + album + "/cover",
                       QJsonObject{{"slots", QJsonArray{"k1", QJsonValue::Null, QJsonValue::Null,
                                                        QJsonValue::Null}}})
                    .ok);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QVERIFY(QFileInfo::exists(root + "/cover-previews/k1.webp") ||
                QFileInfo::exists(root + "/cover-previews/k1.png"));
        // Deleting the album drops the item and the preview nothing references any more.
        QVERIFY(t.call("DELETE", "/api/library/albums/" + album).ok);
        QVERIFY(!QFileInfo::exists(root + "/cover-previews/k1.webp") &&
                !QFileInfo::exists(root + "/cover-previews/k1.png"));
    }
};

QTEST_MAIN(TstAlbums)
#include "tst_albums.moc"
