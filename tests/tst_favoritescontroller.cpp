#include "favoritescontroller.h"
#include "librarytestutil.h"
#include "removalscontroller.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstFavoritesController : public QObject
{
    Q_OBJECT

private slots:

    void lookupAddRemove()
    {
        TestBackend tb;
        FavoritesController favorites(tb.backend.get());
        QSignalSpy changed(&favorites, &FavoritesController::favoriteChanged);

        const QString item = makeItem(tb, "100", "a.jpg");
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(changed.first().at(0).toString(), QString("100"));
        QCOMPARE(changed.first().at(1).toString(), item);
        QVERIFY(changed.first().at(2).toBool());

        const Result found = await([&](auto cb) { favorites.lookup({"100", "999"}, cb); });
        QVERIFY(found.ok);
        const QJsonArray rows = found.data.toObject().value("favorites").toArray();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toObject().value("remoteId").toString(), QString("100"));
        QCOMPARE(rows.first().toObject().value("itemId").toString(), item);

        // Remove by item id, then favorite the held item again through the typed add.
        changed.clear();
        QVERIFY(await([&](auto cb) { favorites.remove(item, cb); }).ok);
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(changed.first().at(0).toString(), QString("100"));
        QVERIFY(!changed.first().at(2).toBool());
        QVERIFY(await([&](auto cb) { favorites.lookup({"100"}, cb); })
                    .data.toObject().value("favorites").toArray().isEmpty());
        const Result added = await([&](auto cb) {
            favorites.add({{"remoteId", "100"}, {"mediaRef", "i:" + item}, {"tags", QStringList{"solo"}},
                           {"width", 800}, {"height", 600}},
                          cb);
        });
        QVERIFY2(added.ok, qPrintable(added.message));
        QCOMPARE(added.data.toObject().value("itemId").toString(), item);

        QCOMPARE(await([&](auto cb) { favorites.remove("missing", cb); }).code, QString("NOT_FOUND"));
    }

    void removalUndo()
    {
        TestBackend tb;
        FavoritesController favorites(tb.backend.get());
        RemovalsController removals(tb.backend.get());
        QSignalSpy undone(&removals, &RemovalsController::undone);
        const QString item = makeItem(tb, "7", "g.gif");
        QVERIFY(await([&](auto cb) { favorites.remove(item, cb); }).ok);

        // The open removal id rides on the page-data layout.
        QString id;
        removals.refresh([&](const QString &removalId) { id = removalId; });
        QTRY_VERIFY(!id.isEmpty());
        QCOMPARE(removals.removalId(), id);

        const Result undo = await([&](auto cb) { removals.undo(id, cb); });
        QVERIFY(undo.ok);
        QCOMPARE(undone.count(), 1);
        QVERIFY(removals.removalId().isEmpty());
        QCOMPARE(await([&](auto cb) { favorites.lookup({"7"}, cb); })
                     .data.toObject().value("favorites").toArray().size(), 1);

        // A used removal cannot be undone again.
        QCOMPARE(await([&](auto cb) { removals.undo(id, cb); }).code, QString("NOT_FOUND"));
        QCOMPARE(await([&](auto cb) { removals.undo("", cb); }).code, QString("NOT_FOUND"));
    }

    // G160: an undo refused while a backup runs has undone nothing: the removal can still be
    // undone once the backup is done, for as long as it is held.
    void undoRefusedByABackupCanBeRepeated()
    {
        TestBackend tb;
        FavoritesController favorites(tb.backend.get());
        const QString item = makeItem(tb, "7", "g.gif");
        QVERIFY(await([&](auto cb) { favorites.remove(item, cb); }).ok);
        // Made after the removal, so that no change of it asks for the id again below.
        RemovalsController removals(tb.backend.get());
        QTRY_VERIFY(!removals.removalId().isEmpty());
        const QString id = removals.removalId();

        tb.backend->setMaintenance(true);
        QCOMPARE(await([&](auto cb) { removals.undo(id, cb); }).code, QString("UNAVAILABLE"));
        tb.backend->setMaintenance(false);
        QCOMPARE(svc::currentRemoval(*tb.backend), id); // still held

        QTRY_COMPARE(removals.removalId(), id);
        QVERIFY(await([&](auto cb) { removals.undo(id, cb); }).ok);
        QCOMPARE(await([&](auto cb) { favorites.lookup({"7"}, cb); })
                     .data.toObject().value("favorites").toArray().size(), 1);
    }

    // G169: Undo is there again after a backup during which its minute seemed over.
    void undoIsBackAfterABackup()
    {
        TestBackend tb;
        FavoritesController favorites(tb.backend.get());
        const QString item = makeItem(tb, "7", "g.gif");
        QVERIFY(await([&](auto cb) { favorites.remove(item, cb); }).ok);
        RemovalsController removals(tb.backend.get());
        QTRY_VERIFY(!removals.removalId().isEmpty());
        const QString id = removals.removalId();
        const qint64 end = QDateTime::currentMSecsSinceEpoch() + 1000;
        tb.backend->db().runBlocking([end](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec(QString("update removal_actions set expires_at = %1").arg(end)));
        });

        tb.backend->setMaintenance(true);
        QTRY_VERIFY(QDateTime::currentMSecsSinceEpoch() > end);
        emit tb.backend->changed("items"); // asks for the removal
        QTRY_VERIFY(removals.removalId().isEmpty());
        tb.backend->setMaintenance(false);
        QTRY_COMPARE(removals.removalId(), id);
        QVERIFY(await([&](auto cb) { removals.undo(id, cb); }).ok);
    }

    // G149: an undo the library could not store (a full disk) can be tried again.
    void unstoredUndoCanBeTriedAgain()
    {
        TestBackend tb;
        FavoritesController favorites(tb.backend.get());
        RemovalsController removals(tb.backend.get());
        const QString item = makeItem(tb, "7", "g.gif");
        QVERIFY(await([&](auto cb) { favorites.remove(item, cb); }).ok);
        QTRY_VERIFY(!removals.removalId().isEmpty());
        const QString id = removals.removalId();
        const auto sql = [&tb](const QString &statement) {
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                QVERIFY(q.exec(statement));
            });
        };
        // Refused at the commit.
        sql("create table t_parent (id integer primary key)");
        sql("create table t_child (ref integer references t_parent (id) deferrable initially deferred)");
        sql("create trigger disk_full before delete on removal_actions begin insert into t_child "
            "values (42); end");
        QCOMPARE(await([&](auto cb) { removals.undo(id, cb); }).code, QString("INTERNAL"));
        QCOMPARE(removals.removalId(), id);
        sql("drop trigger disk_full");
        QVERIFY(await([&](auto cb) { removals.undo(id, cb); }).ok);
        QVERIFY(removals.removalId().isEmpty());

        // One that is gone is forgotten.
        removals.note("gone");
        QCOMPARE(await([&](auto cb) { removals.undo("gone", cb); }).code, QString("NOT_FOUND"));
        QVERIFY(removals.removalId().isEmpty());
    }

};

QTEST_MAIN(TstFavoritesController)
#include "tst_favoritescontroller.moc"
