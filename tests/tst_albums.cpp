#include <QtTest>

#include "backend/library/albumservice.h"
#include "backendtestutil.h"
#include "svccall.h"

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

    /// A saved item whose ready original is a picture of one colour.
    static void addImageItem(TestBackend &t, const QString &id, const QColor &color)
    {
        const QString path = "originals/" + id + ".png";
        const QString root = t.backend->paths().root;
        QDir().mkpath(root + "/originals");
        QImage image(200, 100, QImage::Format_RGB32);
        image.fill(color);
        QVERIFY(image.save(root + "/" + path));
        addItem(t, id, "r-" + id, "x", path);
    }

    /// The cover editor's four slots: these ids, the rest empty.
    static QJsonObject slotsBody(const QStringList &ids)
    {
        QJsonArray four;
        for (int i = 0; i < 4; ++i)
            four.append(i < ids.size() ? QJsonValue(ids.at(i)) : QJsonValue(QJsonValue::Null));
        return {{"slots", four}};
    }

    static QJsonObject coverSlot(TestBackend &t, const QString &album, int index)
    {
        return data(svc::album(svc::be(t), album)).value("cover").toObject().value("slots")
            .toArray().at(index).toObject();
    }

    static QString createAlbum(TestBackend &t, const QString &name)
    {
        const Result r = svc::createAlbum(svc::be(t), QJsonObject{{"name", name}});
        return data(r).value("id").toString();
    }

private slots:
    void albumLifecycle()
    {
        TestBackend t;
        QSignalSpy changed(t.backend.get(), &Backend::changed);
        QVERIFY(!svc::createAlbum(svc::be(t), QJsonObject{{"name", "  "}}).ok);
        QCOMPARE(svc::createAlbum(svc::be(t), QJsonObject{{"name", QString(81, 'x')}}).code, QString("BAD_REQUEST"));
        const Result created = svc::createAlbum(svc::be(t), QJsonObject{{"name", " One "}});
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

        QCOMPARE(data(svc::album(svc::be(t), id)).value("name").toString(),
                 QString("One"));
        QCOMPARE(svc::album(svc::be(t), "nope").code, QString("NOT_FOUND"));

        const Result renamed =
            svc::renameAlbum(svc::be(t), id, QJsonObject{{"name", "Two"}});
        QCOMPARE(data(renamed).value("name").toString(), QString("Two"));
        QCOMPARE(svc::renameAlbum(svc::be(t), id, QJsonObject{{"name", ""}})
                     .code, QString("BAD_REQUEST"));
        QCOMPARE(svc::renameAlbum(svc::be(t), "nope", QJsonObject{{"name", "x"}}).code, QString("NOT_FOUND"));

        const QJsonObject list = data(svc::listAlbums(svc::be(t)));
        QCOMPARE(list.value("albums").toArray().size(), 1);
        QVERIFY(list.value("albumSidebar").toObject().value("pinned").toArray().isEmpty());

        QVERIFY(svc::deleteAlbum(svc::be(t), id).ok);
        QCOMPARE(svc::deleteAlbum(svc::be(t), id).code, QString("NOT_FOUND"));
        QCOMPARE(svc::deleteAlbum(svc::be(t), id).message,
                 QString("Album was not found"));
    }

    void pinOpenAndSidebar()
    {
        TestBackend t;
        const QString a = createAlbum(t, "A");
        const QString b = createAlbum(t, "B");
        const QString c = createAlbum(t, "C");
        const auto pin = [&](const QString &id, const QJsonObject &body) {
            return data(svc::pinAlbum(svc::be(t), id, body));
        };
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
        QVERIFY(data(svc::openAlbum(svc::be(t), c)).isEmpty() == false);
        QCOMPARE(scalar(t, "select temporary_open from albums where id = ?", {c}).toInt(), 0);
        const QJsonObject unpinned = pin(c, {{"pinned", false}});
        QVERIFY(!unpinned.value("album").toObject().value("pinned").toBool());
        const QJsonObject opened = data(svc::openAlbum(svc::be(t), c));
        QVERIFY(opened.value("album").toObject().value("temporary").toBool());
        const QJsonObject closed = data(svc::closeAlbum(svc::be(t), c));
        QVERIFY(!closed.value("album").toObject().value("temporary").toBool());
        QCOMPARE(svc::openAlbum(svc::be(t), "nope").code, QString("NOT_FOUND"));
    }

    // Album lookups and memberships follow the favorites' rule: a post key names its booru, and
    // the same file from another booru is the same item.
    void albumsFollowPostKeys()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Pics");
        addItem(t, "g5", "5", "cat");
        addItem(t, "r5", "5", "dog");
        sql(t, "update saved_items set source = 'rule34.xxx', md5 = ? where id = 'r5'",
            {QString(32, u'a')});
        sql(t, "update post_snapshots set source = 'rule34.xxx' where item_id = 'r5'");
        QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "r5"}}).ok);

        QJsonArray members =
            data(svc::albumLookup(svc::be(t), album, {"5", "rule34.xxx:5", "tbib.org:7"}))
                .value("members")
                .toArray();
        QCOMPARE(members, QJsonArray{"rule34.xxx:5"});
        QCOMPARE(data(svc::memberships(svc::be(t), QString(), "5"))
                     .value("memberships")
                     .toArray()
                     .size(),
                 0);
        QCOMPARE(data(svc::memberships(svc::be(t), QString(), "rule34.xxx:5"))
                     .value("memberships")
                     .toArray()
                     .size(),
                 1);

        // TBIB's 7 is the same file.
        t.backend->postHashes().remember("tbib.org:7", QString(32, u'a'));
        members = data(svc::albumLookup(svc::be(t), album, {"5", "rule34.xxx:5", "tbib.org:7"}))
                      .value("members")
                      .toArray();
        QCOMPARE(members, (QJsonArray{"rule34.xxx:5", "tbib.org:7"}));
        const QJsonArray memberships = data(svc::memberships(svc::be(t), QString(), "tbib.org:7"))
                                           .value("memberships")
                                           .toArray();
        QCOMPARE(memberships.size(), 1);
        QCOMPARE(memberships.at(0).toObject().value("itemId").toString(), QString("r5"));

        // Adding it to the album saves no second item.
        const QJsonObject tbib{{"remoteId", "tbib.org:7"},
                               {"tags", QJsonArray{"dog"}},
                               {"width", 10},
                               {"height", 20},
                               {"fileUrl", "https://tbib.org/images/1/x.jpg"}};
        const QString other = createAlbum(t, "More");
        const Result added = svc::addAlbumItem(svc::be(t), other, tbib);
        QVERIFY(added.ok);
        QCOMPARE(data(added).value("itemId").toString(), QString("r5"));
        QCOMPARE(scalar(t, "select count(*) from saved_items").toInt(), 2);

        // The same file on the same booru is another post: not a member.
        t.backend->postHashes().remember("rule34.xxx:8", QString(32, u'a'));
        QCOMPARE(
            data(svc::albumLookup(svc::be(t), album, {"rule34.xxx:8"})).value("members").toArray(),
            QJsonArray());
        QCOMPARE(data(svc::memberships(svc::be(t), QString(), "rule34.xxx:8"))
                     .value("memberships")
                     .toArray()
                     .size(),
                 0);
    }

    void membershipRemovalAndCover()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Pics");
        addItem(t, "item1", "100", "cat sky");
        addItem(t, "item2", "101", "cat sea");
        QCOMPARE(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"remoteId", "1"}})
                     .code, QString("BAD_REQUEST"));
        QCOMPARE(svc::addAlbumItem(svc::be(t), "nope", QJsonObject{{"itemId", "item1"}})
                     .code, QString("NOT_FOUND"));
        const Result added = svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "item1"}});
        QVERIFY(added.ok);
        QCOMPARE(data(added).value("membership").toString(), QString("album"));
        QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "item2"}})
                    .ok);
        QCOMPARE(data(svc::album(svc::be(t), album)).value("itemCount").toInt(), 2);

        const QJsonObject members =
            data(svc::memberships(svc::be(t), QString(), "100"));
        QCOMPARE(members.value("memberships").toArray().size(), 1);
        QCOMPARE(members.value("memberships").toArray()[0].toObject().value("itemId").toString(),
                 QString("item1"));
        QVERIFY(!svc::memberships(svc::be(t), QString(), QString()).ok);
        const QJsonObject lookup = data(svc::albumLookup(svc::be(t), album, QStringList{"100", "999"}));
        QCOMPARE(lookup.value("members").toArray().size(), 1);

        const QJsonObject sugg = data(
            svc::albumSuggestions(svc::be(t), album, "ca"));
        QCOMPARE(sugg.value("suggestions").toArray()[0].toObject().value("name").toString(),
                 QString("cat sky").split(' ').first());
        QCOMPARE(sugg.value("suggestions").toArray()[0].toObject().value("count").toInt(), 2);

        // cover
        QCOMPARE(svc::albumCover(svc::be(t), album, QJsonObject{{"slots", QJsonArray{QJsonValue::Null, QJsonValue::Null,
                                                         QJsonValue::Null, QJsonValue::Null}}})
                     .code, QString("BAD_REQUEST"));
        QCOMPARE(svc::albumCover(svc::be(t), album, QJsonObject{{"slots", QJsonArray{"stranger", QJsonValue::Null,
                                                         QJsonValue::Null, QJsonValue::Null}}})
                     .message,
                 QString("Cover image is not in this album"));
        const Result cover = svc::albumCover(svc::be(t), album, QJsonObject{{"slots", QJsonArray{"item2", "item1",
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
        QVERIFY(svc::removeAlbumItem(svc::be(t), album, "item1").ok);
        QCOMPARE(svc::removeAlbumItem(svc::be(t), album, "item1").code, QString("NOT_FOUND"));
        QCOMPARE(scalar(t, "select count(*) from removal_actions").toInt(), 1);
        QCOMPARE(scalar(t, "select count(*) from removal_memberships where kind = 'album' and "
                           "album_id = ? and item_id = 'item1'",
                        {album})
                     .toInt(),
                 1);
        // the held item is not retained by anything but the hold: its row was released
        QVERIFY(!svc::currentRemoval(svc::be(t)).isEmpty());
    }

    void deleteIsUndoableThenReleasesOrphans()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Gone");
        addItem(t, "solo", "1", "x");
        addItem(t, "shared", "2", "x");
        sql(t, "insert into album_items (album_id, item_id, added_at) values (?, 'solo', 1)", {album});
        sql(t, "insert into album_items (album_id, item_id, added_at) values (?, 'shared', 7)",
            {album});
        sql(t, "insert into favorites (item_id, favorited_at) values ('shared', 1)");
        sql(t, "update albums set pinned = 1 where id = ?", {album});

        // Deleted: gone from the lists, its items held for Undo.
        QVERIFY(svc::deleteAlbum(svc::be(t), album).ok);
        QCOMPARE(scalar(t, "select count(*) from albums").toInt(), 0);
        QCOMPARE(scalar(t, "select count(*) from album_items").toInt(), 0);
        QCOMPARE(scalar(t, "select count(*) from saved_items where id = 'solo'").toInt(), 1);
        const QString removal = svc::currentRemoval(svc::be(t));
        QVERIFY(!removal.isEmpty());

        // Undo puts the album back as it was, members included.
        QVERIFY(svc::undoRemoval(svc::be(t), removal).ok);
        QCOMPARE(scalar(t, "select name from albums where id = ?", {album}).toString(), QString("Gone"));
        QCOMPARE(scalar(t, "select pinned from albums where id = ?", {album}).toInt(), 1);
        QCOMPARE(scalar(t, "select count(*) from album_items where album_id = ?", {album}).toInt(), 2);
        QCOMPARE(scalar(t, "select added_at from album_items where item_id = 'shared'").toInt(), 7);
        QVERIFY(svc::currentRemoval(svc::be(t)).isEmpty());

        // Deleted again and the hold runs out: only what belonged nowhere else is purged.
        QVERIFY(svc::deleteAlbum(svc::be(t), album).ok);
        sql(t, "update removal_actions set expires_at = 1");
        QVERIFY(svc::currentRemoval(svc::be(t)).isEmpty()); // expires the hold
        QCOMPARE(scalar(t, "select count(*) from saved_items where id = 'solo'").toInt(), 0);
        QCOMPARE(scalar(t, "select count(*) from saved_items where id = 'shared'").toInt(), 1);
    }

    void emptyAlbumDeleteIsUndoable()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Empty");
        QVERIFY(svc::deleteAlbum(svc::be(t), album).ok);
        const QString removal = svc::currentRemoval(svc::be(t));
        QVERIFY(!removal.isEmpty());
        QVERIFY(svc::undoRemoval(svc::be(t), removal).ok);
        QCOMPARE(scalar(t, "select count(*) from albums where id = ?", {album}).toInt(), 1);
    }

    void savedSearches()
    {
        TestBackend t;
        QSignalSpy changed(t.backend.get(), &Backend::changed);
        const QJsonObject body{{"query", " cat "}, {"type", "Artist"}, {"name", "Cats"}};
        const Result created = svc::createSaved(svc::be(t), body);
        QVERIFY2(created.ok, qPrintable(created.message));
        const QJsonObject s = data(created);
        QCOMPARE(s.value("query").toString(), QString("cat"));
        QCOMPARE(s.value("type").toString(), QString("artist"));
        QCOMPARE(s.value("bookmarkLabel").toString(), QString("Save artist"));
        QCOMPARE(s.value("rating").toArray().size(), 4);
        QCOMPARE(s.value("exploration").toObject().value("action").toString(), QString("new-view"));
        QCOMPARE(s.value("cover").toObject().value("fallbackSource").toString(),
                 QString("applied-query"));
        const QString id = s.value("id").toString();

        const Result conflict = svc::createSaved(svc::be(t), QJsonObject{{"query", "cat"}, {"rating", QJsonArray{"General", "Sensitive", "Questionable", "explicit"}}});
        QCOMPARE(conflict.code, QString("CONFLICT"));
        QCOMPARE(conflict.extra.value("matchId").toString(), id);

        QCOMPARE(svc::createSaved(svc::be(t), QJsonObject{{"query", 4}}).code, QString("BAD_REQUEST"));
        QCOMPARE(svc::createSaved(svc::be(t), QJsonObject{{"query", "a"}, {"type", "bogus"}})
                     .code, QString("BAD_REQUEST"));

        const Result matched =
            svc::matchSaved(svc::be(t), QJsonObject{{"query", "cat"}});
        QCOMPARE(data(matched).value("id").toString(), id);
        QVERIFY(svc::matchSaved(svc::be(t), QJsonObject{{"query", "dog"}})
                    .data.isNull());

        QVERIFY(svc::createSaved(svc::be(t), QJsonObject{{"query", ""}, {"sort", "oldest"}})
                    .ok);
        QCOMPARE(data(svc::listSaved(svc::be(t)))
                     .value("savedSearches").toArray().size(),
                 2);
        QCOMPARE(data(svc::listSaved(svc::be(t), "CAT", "artist"))
                     .value("savedSearches").toArray().size(),
                 1);
        QCOMPARE(svc::listSaved(svc::be(t), QString(), "nope").code, QString("BAD_REQUEST"));

        const Result renamed = svc::updateSaved(svc::be(t), id, QJsonObject{{"name", "Felines"}, {"type", "character"}});
        QCOMPARE(data(renamed).value("name").toString(), QString("Felines"));
        QCOMPARE(data(renamed).value("type").toString(), QString("character"));
        QCOMPARE(svc::updateSaved(svc::be(t), id, QJsonObject{}).code, QString("BAD_REQUEST"));
        QCOMPARE(data(svc::openSaved(svc::be(t), id))
                     .value("exploration").toObject().value("query").toString(),
                 QString("cat"));

        // cover: slot ids are remote ids; no preview, so the face has no src
        QCOMPARE(svc::savedCover(svc::be(t), id, QJsonObject{{"slots", QJsonArray{QJsonValue::Null, QJsonValue::Null,
                                                         QJsonValue::Null, QJsonValue::Null}}})
                     .code, QString("BAD_REQUEST"));
        const Result cover = svc::savedCover(svc::be(t), id, QJsonObject{{"slots", QJsonArray{"555", QJsonValue::Null,
                                                                     QJsonValue::Null,
                                                                     QJsonValue::Null}}});
        QVERIFY(cover.ok);
        const QJsonObject face =
            data(cover).value("cover").toObject().value("slots").toArray()[0].toObject();
        QCOMPARE(face.value("itemId").toString(), QString("555"));
        QVERIFY(!face.value("available").toBool());
        QVERIFY(face.value("src").isNull());

        QVERIFY(svc::deleteSaved(svc::be(t), id).ok);
        QCOMPARE(svc::deleteSaved(svc::be(t), id).code, QString("NOT_FOUND"));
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
        QVERIFY(svc::createSaved(svc::be(t), QJsonObject{{"query", "x"}}).ok);

        const QJsonObject all = data(svc::albumsPage(svc::be(t)));
        for (const char *key : {"albums", "albumSidebar", "albumPosts"})
            QVERIFY2(all.contains(QLatin1String(key)), key);
        QCOMPARE(all.value("albumPosts").toObject().value(album).toArray().size(), 2);
        QCOMPARE(data(svc::listSaved(svc::be(t))).value("savedSearches").toArray().size(), 1);

        const QJsonObject page = data(svc::albumPage(svc::be(t), album, "cat", "Oldest"));
        QCOMPARE(page.value("posts").toArray().size(), 1);
        QCOMPARE(page.value("query").toString(), QString("cat"));
        QVERIFY(page.value("searched").toBool());
        QCOMPARE(page.value("sort").toString(), QString("Oldest"));
        const QJsonObject post = page.value("posts").toArray()[0].toObject();
        QCOMPARE(post.value("id").toString(), QString("p1"));
        QCOMPARE(post.value("tags").toString(), QString("cat"));
        QCOMPARE(post.value("src").toString(), QString("/api/library/originals/p1"));
        QVERIFY(post.contains("availability"));

        const QJsonObject plain = data(svc::albumPage(svc::be(t), album));
        QCOMPARE(plain.value("posts").toArray().size(), 2);
        QVERIFY(!plain.value("searched").toBool());
        QCOMPARE(plain.value("sort").toString(), QString("Date added"));

        const Result missing = svc::albumPage(svc::be(t), "nope");
        QCOMPARE(missing.code, QString("NOT_FOUND"));
        QCOMPARE(missing.message, QString("Album was not found"));

        const QJsonObject saved = data(svc::listSaved(svc::be(t)));
        QCOMPARE(saved.value("savedSearches").toArray().size(), 1);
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
        const QJsonObject json = data(svc::album(svc::be(t), album));
        const QJsonObject cover = json.value("cover").toObject();
        QVERIFY(cover.value("fallback").isNull());
        QCOMPARE(cover.value("slots").toArray()[0].toObject().value("itemId").toString(),
                 QString("a0"));

        // A manual cover locks automatic updates.
        QVERIFY(svc::albumCover(svc::be(t), album, QJsonObject{{"slots", QJsonArray{"a4", QJsonValue::Null, QJsonValue::Null,
                                                        QJsonValue::Null}}})
                    .ok);
        service->refreshAutomaticCover(album);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QCOMPARE(scalar(t, "select cover_primary from albums where id = ?", {album}).toString(),
                 QString("a4"));
    }

    // G99: taking back an add is no removal: the open one keeps its hold, also when it holds the
    // very post, and a post nothing else keeps goes at once.
    void takeBackLeavesTheOpenRemovalAlone()
    {
        TestBackend t;
        const QString album = createAlbum(t, "Take back");
        for (const char *id : {"before", "held", "loose"})
            addItem(t, id, id, "x");
        sql(t, "insert into favorites (item_id, favorited_at) values ('before', 1), ('held', 1)");
        const auto takeBack = [&](const QString &id) {
            return runOn(*t.backend, &AlbumService::takeBackAlbumItem, album, id);
        };
        QVERIFY(runOn(*t.backend, &panbooru::backend::library::ItemService::removeFavorites,
                      QStringList{"before", "held"}).ok);
        const QString open = scalar(t, "select id from removal_actions").toString();
        QVERIFY(!open.isEmpty());
        for (const char *id : {"held", "loose"})
            QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", id}}).ok);
        QVERIFY(takeBack("held").ok);
        QVERIFY(takeBack("loose").ok);
        QCOMPARE(takeBack("loose").code, QString("NOT_FOUND"));
        QCOMPARE(scalar(t, "select count(*) from album_items").toInt(), 0);
        QCOMPARE(scalar(t, "select id from removal_actions").toString(), open);
        QCOMPARE(scalar(t, "select count(*) from removal_memberships").toInt(), 2);
        QCOMPARE(scalar(t, "select group_concat(id) from (select id from saved_items order by id)").toString(),
                 QString("before,held"));
        QVERIFY(runOn(*t.backend, &panbooru::backend::library::ItemService::undoRemoval, open).ok);
        QCOMPARE(scalar(t, "select count(*) from favorites").toInt(), 2);
    }

    // G100: the face of a cover image whose post is gone is its kept preview. Its tags and rating
    // are gone too: with a blacklist it counts as a match, and a safe workspace never gets it.
    void coverFaceOfAGonePost()
    {
        TestBackend t;
        auto *service = t.backend->service<AlbumService>();
        const QString root = t.backend->paths().root;
        QDir().mkpath(root + "/originals");
        const QString album = createAlbum(t, "Gone");
        QImage image(200, 100, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(root + "/originals/k.png"));
        addItem(t, "k1", "1", "x", "originals/k.png");
        QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "k1"}}).ok);
        QVERIFY(svc::albumCover(svc::be(t), album, QJsonObject{{"slots", QJsonArray{"k1", QJsonValue::Null,
                                                        QJsonValue::Null, QJsonValue::Null}}}).ok);
        QVERIFY(runOn(*t.backend, &AlbumService::setAlbumShownInSafeMode, album, true).ok);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QVERIFY(runOn(*t.backend, &AlbumService::takeBackAlbumItem, album, QString("k1")).ok);
        QCOMPARE(scalar(t, "select count(*) from saved_items").toInt(), 0);
        const auto face = [&] {
            const Result page = svc::listAlbums(svc::be(t));
            return data(page).value("albums").toArray().first().toObject().value("cover").toObject()
                .value("slots").toArray().first();
        };
        QVERIFY(!face().toObject().value("available").toBool());
        QCOMPARE(face().toObject().value("src").toString(), QString("/api/library/cover-previews/k1"));
        QVERIFY(!face().toObject().value("blacklisted").toBool());
        t.backend->setBlacklist("ws", panbooru::core::BlacklistList{{"gore"}, {}});
        QVERIFY(face().toObject().value("blacklisted").toBool());
        t.backend->setSafeMode(true);
        QVERIFY(face().isNull());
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
        QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "k1"}})
                    .ok);
        QVERIFY(svc::albumCover(svc::be(t), album, QJsonObject{{"slots", QJsonArray{"k1", QJsonValue::Null, QJsonValue::Null,
                                                        QJsonValue::Null}}})
                    .ok);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QVERIFY(QFileInfo::exists(root + "/cover-previews/k1.webp") ||
                QFileInfo::exists(root + "/cover-previews/k1.png"));
        // Deleting the album drops the item and the preview nothing references any more.
        QVERIFY(svc::deleteAlbum(svc::be(t), album).ok);
        QVERIFY(!QFileInfo::exists(root + "/cover-previews/k1.webp") &&
                !QFileInfo::exists(root + "/cover-previews/k1.png"));
    }

    // G93: a cover image whose post is gone lives on in its small preview only. Deleting the
    // album and undoing that brings the album back with the picture.
    void undoneAlbumDeletionKeepsTheCoverOfAPurgedPost()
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
        QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "k1"}}).ok);
        QVERIFY(svc::albumCover(svc::be(t), album,
                                QJsonObject{{"slots", QJsonArray{"k1", QJsonValue::Null,
                                                                 QJsonValue::Null, QJsonValue::Null}}})
                    .ok);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        const auto coverSrc = [&] {
            return data(svc::album(svc::be(t), album)).value("cover").toObject().value("slots")
                .toArray().at(0).toObject().value("src").toString();
        };

        // The post leaves the album, and the library when the undo minute is over.
        QVERIFY(svc::removeAlbumItem(svc::be(t), album, "k1").ok);
        sql(t, "update removal_actions set expires_at = 1");
        QVERIFY(svc::currentRemoval(svc::be(t)).isEmpty());
        QCOMPARE(scalar(t, "select count(*) from saved_items").toInt(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        const QString before = coverSrc();
        QVERIFY(!before.isEmpty());

        QVERIFY(svc::deleteAlbum(svc::be(t), album).ok);
        QVERIFY(svc::undoRemoval(svc::be(t), svc::currentRemoval(svc::be(t))).ok);
        QCOMPARE(coverSrc(), before);

        // Without Undo the picture goes when the undo minute is over.
        const QDir previews(root + "/cover-previews");
        QVERIFY(svc::deleteAlbum(svc::be(t), album).ok);
        QCOMPARE(previews.entryList(QDir::Files).size(), 1);
        sql(t, "update removal_actions set expires_at = 1");
        QVERIFY(svc::currentRemoval(svc::be(t)).isEmpty());
        QCOMPARE(previews.entryList(QDir::Files), QStringList());
    }

    // G157: undoing an album's deletion brings the cover back whole: its pictures outlive their
    // posts again, also those whose posts were still in the library.
    void undoneAlbumDeletionKeepsTheCoverIndependentOfItsPosts()
    {
        TestBackend t;
        auto *service = t.backend->service<AlbumService>();
        const QString root = t.backend->paths().root;
        const QString album = createAlbum(t, "Keep");
        addImageItem(t, "k1", Qt::blue);
        QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "k1"}}).ok);
        QVERIFY(svc::albumCover(svc::be(t), album, slotsBody({"k1"})).ok);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        const QDir previews(root + "/cover-previews");
        QCOMPARE(previews.entryList(QDir::Files).size(), 1);

        QVERIFY(svc::deleteAlbum(svc::be(t), album).ok);
        QVERIFY(svc::undoRemoval(svc::be(t), svc::currentRemoval(svc::be(t))).ok);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QCOMPARE(coverSlot(t, album, 0).value("itemId").toString(), QString("k1"));

        // Later the post leaves the album, and the library when the undo minute is over.
        QVERIFY(svc::removeAlbumItem(svc::be(t), album, "k1").ok);
        sql(t, "update removal_actions set expires_at = 1");
        QVERIFY(svc::currentRemoval(svc::be(t)).isEmpty());
        QCOMPARE(scalar(t, "select count(*) from saved_items").toInt(), 0);
        QCOMPARE(coverSlot(t, album, 0).value("itemId").toString(), QString("k1"));
        QCOMPARE(coverSlot(t, album, 0).value("src").toString(),
                 QString("/api/library/cover-previews/k1"));
    }

    // G156: a cover keeps the picture of a post that left the album, so the editor sends it back
    // with the others. Changing another picture must work and leave that one alone.
    void coverWithADepartedPictureCanBeEdited()
    {
        TestBackend t;
        auto *service = t.backend->service<AlbumService>();
        const QString album = createAlbum(t, "Edit");
        for (const auto &[id, color] : {std::pair{"a", Qt::red}, {"b", Qt::green}, {"c", Qt::blue}}) {
            addImageItem(t, id, color);
            QVERIFY(svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", id}}).ok);
        }
        addImageItem(t, "stranger", Qt::white);
        QVERIFY(svc::albumCover(svc::be(t), album, slotsBody({"a", "b"})).ok);
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);

        QVERIFY(svc::removeAlbumItem(svc::be(t), album, "b").ok);
        sql(t, "update removal_actions set expires_at = 1");
        QVERIFY(svc::currentRemoval(svc::be(t)).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        const QString kept = "/api/library/cover-previews/b";
        QCOMPARE(coverSlot(t, album, 1).value("src").toString(), kept);

        const Result saved = svc::albumCover(svc::be(t), album, slotsBody({"c", "b"}));
        QVERIFY2(saved.ok, qPrintable(saved.message));
        QTRY_VERIFY_WITH_TIMEOUT(service->covers().idle(), 10000);
        QCOMPARE(coverSlot(t, album, 0).value("itemId").toString(), QString("c"));
        QCOMPARE(coverSlot(t, album, 1).value("src").toString(), kept);

        // Neither in the album nor on its cover: still refused.
        QVERIFY(!svc::albumCover(svc::be(t), album, slotsBody({"stranger", "b"})).ok);
        QVERIFY(!svc::albumCover(svc::be(t), album, slotsBody({"a1", "b"})).ok);
    }

    // G149: what the library could not store (a full disk) is no success, and the failure doesn't
    // blame the album or the post.
    void unstoredLibraryChangesAreErrors_data()
    {
        QTest::addColumn<QString>("trigger");
        QTest::addColumn<QString>("action");
        // A single statement fails itself. In a transaction the full disk shows at COMMIT, where
        // SQLite also reports a broken deferred constraint.
        const QString refuse = " begin select raise(abort, 'database or disk is full'); end";
        QTest::newRow("add to album") << "insert on album_items" + refuse << "add";
        QTest::newRow("rename album") << "update on albums" + refuse << "rename";
        QTest::newRow("create album") << "insert on albums" + refuse << "create";
        QTest::newRow("favorite")
            << "insert on favorites begin insert into t_child values (42); end" << "favorite";
        QTest::newRow("favorite, one statement") << "insert on favorites" + refuse << "favorite";
        QTest::newRow("add an unknown post") << "insert on album_items" + refuse << "add post";
        QTest::newRow("remove favorite") << "delete on favorites" + refuse << "unfavorite";
        QTest::newRow("remove from album") << "delete on album_items" + refuse << "remove";
        QTest::newRow("pin album") << "update on albums" + refuse << "pin";
        QTest::newRow("open album") << "update on albums" + refuse << "open";
        QTest::newRow("close album") << "update on albums" + refuse << "close";
        QTest::newRow("show in safe mode") << "update on albums" + refuse << "show";
        QTest::newRow("album cover") << "update on albums" + refuse << "cover";
        QTest::newRow("delete album") << "delete on albums" + refuse << "delete";
        QTest::newRow("undo") << "delete on removal_actions begin insert into t_child values (42); end"
                              << "undo";
        QTest::newRow("rename saved search") << "update on saved_searches" + refuse << "rename saved";
        QTest::newRow("saved search cover")
            << "update of cover_unsafe on saved_searches" + refuse << "saved cover";
        QTest::newRow("delete saved search") << "delete on saved_searches" + refuse << "delete saved";
    }

    void unstoredLibraryChangesAreErrors()
    {
        QFETCH(QString, trigger);
        QFETCH(QString, action);
        TestBackend t;
        const QString album = createAlbum(t, "Before");
        addItem(t, "k1", "1", "x");
        addItem(t, "k2", "2", "x");
        const QString filled = createAlbum(t, "Filled");
        QVERIFY(svc::addAlbumItem(svc::be(t), filled, QJsonObject{{"itemId", "k2"}}).ok);
        const QString favorite =
            data(svc::addFavorite(svc::be(t), QJsonObject{{"itemId", "k2"}})).value("itemId").toString();
        QVERIFY(!favorite.isEmpty());
        const QString search =
            data(svc::createSaved(svc::be(t), QJsonObject{{"query", "cat"}})).value("id").toString();
        QVERIFY(!search.isEmpty());
        QString removal;
        if (action == "undo") {
            QVERIFY(svc::removeFavorite(svc::be(t), favorite).ok);
            removal = svc::currentRemoval(svc::be(t));
        }
        const auto act = [&] {
            if (action == "add post")
                return svc::addAlbumItem(svc::be(t), album,
                                         QJsonObject{{"remoteId", "77"},
                                                     {"tags", QJsonArray{"x"}},
                                                     {"width", 10},
                                                     {"height", 20},
                                                     {"fileUrl", "https://img.example/a/77.jpg"},
                                                     {"rating", "general"}});
            if (action == "unfavorite")
                return svc::removeFavorite(svc::be(t), favorite);
            if (action == "remove")
                return svc::removeAlbumItem(svc::be(t), filled, "k2");
            if (action == "pin")
                return svc::pinAlbum(svc::be(t), album, QJsonObject{{"pinned", true}});
            if (action == "open")
                return svc::openAlbum(svc::be(t), album);
            if (action == "close")
                return svc::closeAlbum(svc::be(t), album);
            if (action == "show")
                return svc::showInSafeMode(svc::be(t), album, QJsonObject{{"showInSafeMode", true}});
            if (action == "cover")
                return svc::albumCover(svc::be(t), filled, slotsBody({"k2"}));
            if (action == "delete")
                return svc::deleteAlbum(svc::be(t), filled);
            if (action == "undo")
                return svc::undoRemoval(svc::be(t), removal);
            if (action == "rename saved")
                return svc::updateSaved(svc::be(t), search, QJsonObject{{"name", "Cats"}});
            if (action == "saved cover")
                return svc::savedCover(svc::be(t), search, slotsBody({"k2"}));
            if (action == "delete saved")
                return svc::deleteSaved(svc::be(t), search);
            if (action == "add")
                return svc::addAlbumItem(svc::be(t), album, QJsonObject{{"itemId", "k1"}});
            if (action == "rename")
                return svc::renameAlbum(svc::be(t), album, QJsonObject{{"name", "After"}});
            if (action == "create")
                return svc::createAlbum(svc::be(t), QJsonObject{{"name", "Second"}});
            return svc::addFavorite(svc::be(t), QJsonObject{{"itemId", "k1"}});
        };
        sql(t, "create table t_parent (id integer primary key)");
        sql(t, "create table t_child (ref integer references t_parent (id) deferrable initially deferred)");
        sql(t, "create trigger disk_full before " + trigger);
        const Result r = act();
        QVERIFY2(!r.ok, "reported as done, though nothing was stored");
        QVERIFY2(r.code != "NOT_FOUND" && r.code != "BAD_REQUEST", qPrintable(r.message));
        sql(t, "drop trigger disk_full");
        const Result again = act();
        QVERIFY2(again.ok, qPrintable(again.message));
    }
};

QTEST_MAIN(TstAlbums)
#include "tst_albums.moc"
