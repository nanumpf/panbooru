#include "favoritescontroller.h"
#include "librarytestutil.h"
#include "removalscontroller.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstFavoritesController : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { panbooru::app::setAppBackend(nullptr); }

    void lookupAddRemove()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        FavoritesController favorites;
        QSignalSpy changed(&favorites, &FavoritesController::favoritesChanged);

        const QString item = makeItem(tb, "100", "a.jpg");
        QVERIFY(changed.wait(2000));

        const Result found = await([&](auto cb) { favorites.lookup({"100", "999"}, cb); });
        QVERIFY(found.ok);
        const QJsonArray rows = found.data.toObject().value("favorites").toArray();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toObject().value("remoteId").toString(), QString("100"));
        QCOMPARE(rows.first().toObject().value("itemId").toString(), item);

        // Remove by item id, then favorite the held item again through the typed add.
        changed.clear();
        QVERIFY(await([&](auto cb) { favorites.remove(item, cb); }).ok);
        QVERIFY(changed.wait(2000));
        QVERIFY(await([&](auto cb) { favorites.lookup({"100"}, cb); })
                    .data.toObject().value("favorites").toArray().isEmpty());
        const Result added = await([&](auto cb) {
            favorites.add({{"remoteId", "100"}, {"mediaRef", "i:" + item}, {"tags", QStringList{"solo"}},
                           {"width", 800}, {"height", 600}},
                          cb);
        });
        QVERIFY2(added.ok, qPrintable(added.message));
        QCOMPARE(added.data.toObject().value("itemId").toString(), item);

        QCOMPARE(await([&](auto cb) { favorites.remove("missing", cb); }).status, 404);
    }

    void removalUndo()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        FavoritesController favorites;
        RemovalsController removals;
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
        QCOMPARE(await([&](auto cb) { removals.undo(id, cb); }).status, 404);
        QCOMPARE(await([&](auto cb) { removals.undo("", cb); }).status, 404);
    }

    void noteLayout()
    {
        RemovalsController removals;
        removals.noteLayout({{"removalId", "abc"}});
        QCOMPARE(removals.removalId(), QString("abc"));
        removals.noteLayout({{"removalId", QVariant()}});
        QVERIFY(removals.removalId().isEmpty());
        removals.noteLayout({{"other", 1}});
        QVERIFY(removals.removalId().isEmpty());
    }
};

QTEST_MAIN(TstFavoritesController)
#include "tst_favoritescontroller.moc"
