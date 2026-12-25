#include <QtTest>

#include "backend/library/search.h"
#include "backendtestutil.h"
#include "collectioncontroller.h"
#include "svccall.h"

#include <QSignalSpy>
#include <QSqlQuery>

// Tag blacklist in albums and favorites (docs/features/tag-blacklist.md, "Albums and Favorites:
// blur" and "Library searches"): Blur marks, Hide removes before offset/limit, Show does nothing.

using namespace panbooru::backend;
using library::SearchBlacklist;
using library::SearchSpec;

namespace
{
QJsonObject post(const QString &remoteId, const QStringList &tags,
                 const QString &rating = "general")
{
    return {{"remoteId", remoteId},
            {"tags", QJsonArray::fromStringList(tags)},
            {"width", 800},
            {"height", 600},
            {"rating", rating},
            {"score", 5},
            {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + remoteId + ".jpg"}};
}

panbooru::core::BlacklistList list(const QStringList &tags, const QStringList &ratings = {})
{
    return {tags, ratings};
}

QStringList remoteIds(const QJsonArray &items)
{
    QStringList out;
    for (const QJsonValue &v : items)
        out << v.toObject().value("remoteId").toString();
    out.sort();
    return out;
}
} // namespace

class TstBlacklistCollections : public QObject
{
    Q_OBJECT

    /// Six favorites: 2 and 4 have "gore", 5 is explicit; 1, 3 and 6 are clean.
    static QHash<QString, QString> seed(TestBackend &tb)
    {
        QHash<QString, QString> ids;
        const QList<QJsonObject> posts{
            post("1", {"solo"}),          post("2", {"solo", "gore"}),     post("3", {"solo"}),
            post("4", {"gore", "blood"}), post("5", {"solo"}, "explicit"), post("6", {"solo"})};
        for (const QJsonObject &p : posts) {
            const Result r = svc::addFavorite(svc::be(tb), p);
            if (!r.ok)
                qFatal("addFavorite failed");
            ids.insert(p.value("remoteId").toString(),
                       r.data.toObject().value("itemId").toString());
        }
        return ids;
    }

    static library::SearchResult search(TestBackend &tb, SearchBlacklist::Mode mode, int offset,
                                        int limit)
    {
        SearchSpec spec;
        spec.blacklist = {mode, list({"gore"}, {"explicit"})};
        spec.offset = offset;
        spec.limit = limit;
        library::SearchResult out;
        tb.backend->db().runBlocking(
            [&](QSqlDatabase &db) { out = library::searchItems(db, spec); });
        return out;
    }

private slots:
    void hideKeepsPagesFullAndTotalRight()
    {
        TestBackend tb;
        seed(tb);
        const library::SearchResult first = search(tb, SearchBlacklist::Mode::Hide, 0, 2);
        QCOMPARE(first.total, 3);
        QCOMPARE(first.rows.size(), 2);
        const library::SearchResult second = search(tb, SearchBlacklist::Mode::Hide, 2, 2);
        QCOMPARE(second.total, 3);
        QCOMPARE(second.rows.size(), 1);
        QStringList seen;
        for (const auto &row : first.rows + second.rows) {
            seen << row.remoteId;
            QVERIFY(row.blacklistTag.isEmpty());
        }
        seen.sort();
        QCOMPARE(seen, QStringList({"1", "3", "6"}));

        // Counts do not apply the blacklist.
        int count = 0;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            count = library::countItems(db, SearchSpec::Scope::Favorites);
        });
        QCOMPARE(count, 6);
    }

    void blurMarksRowsWithTheMatchingTag()
    {
        TestBackend tb;
        seed(tb);
        const library::SearchResult all = search(tb, SearchBlacklist::Mode::Blur, 0, -1);
        QCOMPARE(all.total, 6);
        QHash<QString, QString> tags;
        for (const auto &row : all.rows)
            tags.insert(row.remoteId, row.blacklistTag);
        QCOMPARE(tags.value("1"), QString());
        QCOMPARE(tags.value("2"), QString("gore"));
        QCOMPARE(tags.value("4"), QString("gore"));
        QCOMPARE(tags.value("5"), QString("rating:explicit"));

        // Through the service, with the backend's current list.
        tb.backend->setBlacklist("ws", list({"blood"}));
        const QJsonArray items =
            svc::favoritesPage(svc::be(tb), {}, {}, SearchBlacklist::Mode::Blur)
                .data.toObject()
                .value("favorites")
                .toArray();
        QCOMPARE(items.size(), 6);
        for (const QJsonValue &v : items) {
            const QJsonObject item = v.toObject();
            const bool four = item.value("remoteId").toString() == "4";
            QCOMPARE(item.value("blacklisted").toBool(), four);
            QCOMPARE(item.value("blacklistTag").toString(), four ? QString("blood") : QString());
        }
    }

    void showChangesNothing()
    {
        TestBackend tb;
        seed(tb);
        const library::SearchResult shown = search(tb, SearchBlacklist::Mode::Show, 0, -1);
        SearchSpec plain;
        library::SearchResult none;
        tb.backend->db().runBlocking(
            [&](QSqlDatabase &db) { none = library::searchItems(db, plain); });
        QCOMPARE(shown.total, none.total);
        QCOMPARE(shown.rows.size(), none.rows.size());
        for (qsizetype i = 0; i < shown.rows.size(); ++i) {
            QCOMPARE(shown.rows[i].id, none.rows[i].id);
            QVERIFY(shown.rows[i].blacklistTag.isEmpty());
        }
    }

    void servicePagesUseTheCurrentList()
    {
        TestBackend tb;
        seed(tb);
        tb.backend->setBlacklist("ws", list({"gore"}));
        QCOMPARE(remoteIds(svc::favoritesPage(svc::be(tb), {}, {}, SearchBlacklist::Mode::Hide)
                               .data.toObject()
                               .value("favorites")
                               .toArray()),
                 QStringList({"1", "3", "5", "6"}));
        tb.backend->setBlacklist("ws", {});
        QCOMPARE(svc::favoritesPage(svc::be(tb), {}, {}, SearchBlacklist::Mode::Hide)
                     .data.toObject()
                     .value("favorites")
                     .toArray()
                     .size(),
                 6);
    }

    void albumPageAndCovers()
    {
        TestBackend tb;
        const QHash<QString, QString> ids = seed(tb);
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec(
                "insert into albums (id, name, created_at, updated_at) values ('al', 'A', 1, 1)"));
            int at = 1;
            for (const QString remote : {"2", "1", "4"})
                QVERIFY(
                    q.exec(QString("insert into album_items (album_id, item_id, added_at) values "
                                   "('al', '%1', %2)")
                               .arg(ids.value(remote))
                               .arg(at++)));
        });
        tb.backend->setBlacklist("ws", list({"gore"}));

        const QJsonObject hidden =
            svc::albumPage(svc::be(tb), "al", {}, {}, SearchBlacklist::Mode::Hide).data.toObject();
        QCOMPARE(remoteIds(hidden.value("posts").toArray()), QStringList({"1"}));
        // The album count is not filtered.
        QCOMPARE(hidden.value("album").toObject().value("itemCount").toInt(), 3);

        // The first cover face (the first item added, "2") is blacklisted, "1" is not.
        const QJsonArray faces = hidden.value("album")
                                     .toObject()
                                     .value("cover")
                                     .toObject()
                                     .value("firstItems")
                                     .toArray();
        QCOMPARE(faces.size(), 3);
        QCOMPARE(faces.at(0).toObject().value("itemId").toString(), ids.value("2"));
        QVERIFY(faces.at(0).toObject().value("blacklisted").toBool());
        QVERIFY(!faces.at(1).toObject().value("blacklisted").toBool());

        const QJsonArray listed =
            svc::listAlbums(svc::be(tb)).data.toObject().value("albums").toArray();
        QVERIFY(listed.at(0)
                    .toObject()
                    .value("cover")
                    .toObject()
                    .value("firstItems")
                    .toArray()
                    .at(0)
                    .toObject()
                    .value("blacklisted")
                    .toBool());

        tb.backend->setBlacklist("ws", {});
        const QJsonArray clean =
            svc::listAlbums(svc::be(tb)).data.toObject().value("albums").toArray();
        QVERIFY(!clean.at(0)
                     .toObject()
                     .value("cover")
                     .toObject()
                     .value("firstItems")
                     .toArray()
                     .at(0)
                     .toObject()
                     .value("blacklisted")
                     .toBool());
    }

    void collectionReloadsWhenTheBlacklistChanges()
    {
        TestBackend tb;
        CollectionController controller(tb.backend.get());
        QSignalSpy reload(&controller, &CollectionController::contentChanged);
        tb.backend->setBlacklist("ws", list({"gore"}));
        QVERIFY(reload.wait(1000));
        reload.clear();
        controller.setBlacklistMode("hide");
        QVERIFY(reload.wait(1000));
    }

    // G166: the album in the reply to a change of it (open, pin, close, rename, cover) goes straight into the
    // sidebar's list, so its cover faces are marked as in that list ("a blurred post used as a
    // cover is drawn blurred on album cards and the sidebar thumbnail").
    void openedPinnedAndClosedAlbumsMarkTheirCover()
    {
        TestBackend tb;
        tb.backend->setBlacklist("ws", list({"gore"}));
        const QString album = svc::createAlbum(svc::be(tb), QJsonObject{{"name", "A"}})
                                  .data.toObject().value("id").toString();
        QVERIFY(svc::addAlbumItem(svc::be(tb), album, post("2", {"gore"})).ok);

        const auto marked = [](const QJsonValue &a) {
            const QJsonArray faces =
                a.toObject().value("cover").toObject().value("firstItems").toArray();
            return faces.size() == 1 && faces.at(0).toObject().value("blacklisted").toBool();
        };
        const auto replied = [&](const Result &r) {
            return r.ok && marked(r.data.toObject().value("album"));
        };
        QVERIFY(marked(svc::listAlbums(svc::be(tb)).data.toObject().value("albums").toArray().at(0)));
        QVERIFY2(replied(svc::openAlbum(svc::be(tb), album)), "opened");
        QVERIFY2(replied(svc::closeAlbum(svc::be(tb), album)), "closed");
        QVERIFY2(replied(svc::pinAlbum(svc::be(tb), album, QJsonObject{{"pinned", true}})), "pinned");
        QVERIFY2(replied(svc::pinAlbum(svc::be(tb), album, QJsonObject{{"pinned", false}})), "unpinned");
        const Result renamed = svc::renameAlbum(svc::be(tb), album, QJsonObject{{"name", "B"}});
        QVERIFY2(renamed.ok && marked(renamed.data), "renamed");
        const QString item = svc::album(svc::be(tb), album).data.toObject().value("cover").toObject()
                                 .value("firstItems").toArray().at(0).toObject().value("itemId").toString();
        const Result covered = svc::albumCover(
            svc::be(tb), album,
            QJsonObject{{"slots", QJsonArray{item, QJsonValue::Null, QJsonValue::Null, QJsonValue::Null}}});
        QVERIFY2(covered.ok, qPrintable(covered.message));
        QVERIFY2(covered.data.toObject().value("cover").toObject().value("slots").toArray().at(0)
                     .toObject().value("blacklisted").toBool(), "cover");
    }
};

QTEST_MAIN(TstBlacklistCollections)
#include "tst_blacklistcollections.moc"
