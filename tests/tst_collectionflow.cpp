#include <QtTest>

#include "backend/library/albumservice.h"
#include "backendtestutil.h"
#include "svccall.h"
#include "core/devalue.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>

using namespace panbooru::backend;

namespace
{
QJsonObject post(const QString &remoteId, const QString &file, const QStringList &tags)
{
    return {{"remoteId", remoteId},
            {"tags", QJsonArray::fromStringList(tags)},
            {"width", 800},
            {"height", 600},
            {"rating", "general"},
            {"score", 5},
            {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + file}};
}

QJsonObject object(const Result &r)
{
    return r.data.toObject();
}

QStringList keys(const QJsonObject &o)
{
    QStringList k = o.keys();
    k.sort();
    return k;
}

/// The key set of the `layout` (node 0) and `page` (node 1) objects of a recorded page-data reply.
QPair<QStringList, QStringList> recordedKeys(const QString &name)
{
    QFile file(QStringLiteral(VECTORS_DIR "/../../docs/api/pagedata/") + name);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonArray nodes =
        QJsonDocument::fromJson(file.readAll()).object().value("response").toObject().value("nodes").toArray();
    QList<QStringList> out;
    for (const QJsonValue &node : nodes) {
        if (node.toObject().value("type").toString() != "data")
            continue;
        const auto decoded = panbooru::core::devalueUnflatten(node.toObject().value("data"));
        out.append(keys(decoded.value.toObject()));
    }
    return out.size() >= 2 ? QPair<QStringList, QStringList>{out[0], out[1]}
                           : QPair<QStringList, QStringList>{};
}
} // namespace

class TstCollectionFlow : public QObject
{
    Q_OBJECT

    static QVariant scalar(TestBackend &tb, const QString &sql)
    {
        QVariant out;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (q.exec(sql) && q.next())
                out = q.value(0);
        });
        return out;
    }

    static QStringList remoteIds(const QJsonArray &posts)
    {
        QStringList ids;
        for (const QJsonValue &p : posts)
            ids.append(p.toObject().value("remoteId").toString());
        return ids;
    }

private slots:
    void saveAlbumSearchRemoveUndo()
    {
        TestBackend tb;
        const QString album =
            object(svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Mix"}}))
                .value("id").toString();
        QVERIFY(!album.isEmpty());

        // Favorite a post, then add a remote post body to the album: same post dedupes to one item.
        const Result fav = svc::addFavorite(svc::be(tb), post("100", "a.jpg", {"cat", "sky"}));
        QVERIFY(fav.ok);
        const QString favId = object(fav).value("itemId").toString();
        const Result viaAlbum =
            svc::addAlbumItem(svc::be(tb), album, post("100", "a.jpg", {"cat", "sky"}));
        QVERIFY2(viaAlbum.ok, qPrintable(viaAlbum.message));
        QCOMPARE(object(viaAlbum).value("itemId").toString(), favId);
        QCOMPARE(object(viaAlbum).value("membership").toString(), QString("album"));
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 1);

        // A post saved only by album route (remote body) creates its item and original job.
        const Result second =
            svc::addAlbumItem(svc::be(tb), album, post("101", "b.jpg", {"dog", "sky"}));
        QVERIFY(second.ok);
        const QString secondId = object(second).value("itemId").toString();
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 2);
        QCOMPARE(scalar(tb, "select count(*) from jobs").toInt(), 2);
        QCOMPARE(scalar(tb, "select count(*) from album_items").toInt(), 2);
        QCOMPARE(svc::addAlbumItem(svc::be(tb), album, QJsonObject{{"remoteId", "9"}}).status,
                 400);

        // Album search and suggestions go through the shared code.
        const auto page = [&](const QString &query) {
            return object(svc::albumPage(svc::be(tb), album, query));
        };
        QCOMPARE(remoteIds(page("").value("posts").toArray()).size(), 2);
        const QJsonObject cats = page("cat");
        QCOMPARE(remoteIds(cats.value("posts").toArray()), QStringList{"100"});
        QVERIFY(cats.value("searched").toBool());
        QCOMPARE(remoteIds(page("-cat").value("posts").toArray()), QStringList{"101"});
        const QJsonObject first = page("").value("posts").toArray().first().toObject();
        QVERIFY(first.contains("mediaRef"));
        QVERIFY(first.contains("tagList"));
        QVERIFY(!first.value("fileUrl").isString());
        const QJsonArray sug = object(svc::albumSuggestions(svc::be(tb), album, "s"))
                                   .value("suggestions").toArray();
        QCOMPARE(sug.first().toObject().value("name").toString(), QString("sky"));
        QCOMPARE(sug.first().toObject().value("count").toInt(), 2);
        QCOMPARE(svc::albumSuggestions(svc::be(tb), "nope", "s").status, 404);

        // Remove from the album: undoable.
        QVERIFY(svc::removeAlbumItem(svc::be(tb), album, secondId).ok);
        QCOMPARE(svc::removeAlbumItem(svc::be(tb), album, secondId).status, 404);
        QCOMPARE(scalar(tb, "select count(*) from saved_items").toInt(), 2); // held, not purged yet
        const QString removalId = svc::currentRemoval(svc::be(tb));
        QVERIFY(!removalId.isEmpty());
        QCOMPARE(page("").value("posts").toArray().size(), 1);

        const Result undone = svc::undoRemoval(svc::be(tb), removalId);
        QVERIFY(undone.ok);
        QVERIFY(object(undone).value("restored").toBool());
        QCOMPARE(page("").value("posts").toArray().size(), 2);
        QVERIFY(svc::currentRemoval(svc::be(tb)).isEmpty());

        // An item kept by a favorite survives leaving the album.
        QVERIFY(svc::removeAlbumItem(svc::be(tb), album, favId).ok);
        QCOMPARE(scalar(tb, "select count(*) from favorites where item_id = '" + favId + "'").toInt(), 1);
    }

    void savedSearchCreateMatchConflict()
    {
        TestBackend tb;
        const Result created = svc::createSaved(svc::be(tb), QJsonObject{{"query", "cat sky"}, {"name", "Skies"}});
        QVERIFY(created.ok);
        const QString id = object(created).value("id").toString();
        QCOMPARE(object(svc::matchSaved(svc::be(tb), QJsonObject{{"query", "cat sky"}}))
                     .value("id").toString(),
                 id);
        const Result conflict =
            svc::createSaved(svc::be(tb), QJsonObject{{"query", "cat sky"}});
        QCOMPARE(conflict.status, 409);
        QCOMPARE(conflict.extra.value("matchId").toString(), id);
        // The saved search shows in the list until it is deleted.
        const QJsonObject saved = object(svc::listSaved(svc::be(tb)));
        QCOMPARE(saved.value("savedSearches").toArray().size(), 1);
        QVERIFY(svc::deleteSaved(svc::be(tb), id).ok);
        QCOMPARE(object(svc::listSaved(svc::be(tb))).value("savedSearches").toArray().size(), 0);
    }

    void pageDataShapes()
    {
        TestBackend tb;
        const QString album =
            object(svc::createAlbum(svc::be(tb), QJsonObject{{"name", "Mix"}}))
                .value("id").toString();
        QVERIFY(svc::addFavorite(svc::be(tb), post("100", "a.jpg", {"cat"})).ok);
        QVERIFY(svc::addAlbumItem(svc::be(tb), album, post("100", "a.jpg", {"cat"})).ok);

        // The typed page calls answer with the recorded page keys (the albums page also carries
        // the sidebar, which used to come from the layout).
        QCOMPARE(keys(object(svc::favoritesPage(svc::be(tb), "", "Newest"))),
                 recordedKeys("favorites.json").second);
        QCOMPARE(keys(object(svc::albumPage(svc::be(tb), album))), recordedKeys("album.json").second);
        QStringList albums = recordedKeys("albums.json").second;
        albums.append("albumSidebar");
        albums.removeDuplicates();
        albums.sort();
        QCOMPARE(keys(object(svc::albumsPage(svc::be(tb)))), albums);
        QCOMPARE(keys(object(svc::listSaved(svc::be(tb)))), recordedKeys("saved.json").second);
        QCOMPARE(svc::albumPage(svc::be(tb), "nope").status, 404);
    }

    void favoritesPageSurvivesTagRefreshWithoutCredentials()
    {
        TestBackend tb;
        QVERIFY(svc::addFavorite(svc::be(tb), post("100", "a.jpg", {"cat"})).ok);
        // No Gelbooru credentials: the refresh is skipped and the page still answers.
        QVERIFY(svc::favoritesPage(svc::be(tb)).ok);
        QVERIFY(svc::favoritesPage(svc::be(tb)).ok);
    }
};

QTEST_MAIN(TstCollectionFlow)
#include "tst_collectionflow.moc"
