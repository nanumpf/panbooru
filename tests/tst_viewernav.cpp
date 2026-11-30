#include "core/viewernav.h"
#include "viewerlogic.h"

#include <QtTest>

using namespace panbooru::core;

class TstViewerNav : public QObject
{
    Q_OBJECT
private slots:
    void steps()
    {
        const QStringList ids{"a", "b", "c"};
        QCOMPARE(viewerStep(ids, "a", 1), 1);
        QCOMPARE(viewerStep(ids, "c", 1), -1);
        QCOMPARE(viewerStep(ids, "a", -1), -1);
        QCOMPARE(viewerStep(ids, "b", -1), 0);
        QCOMPARE(viewerStep(ids, "zz", 1), -1);
    }
    void loadsMoreNearTheEnd()
    {
        QVERIFY(!viewerWantsMore(0, 0));
        QVERIFY(!viewerWantsMore(3, 20));
        QVERIFY(viewerWantsMore(14, 20));
        QVERIFY(viewerWantsMore(0, 3));
    }
    void afterRemoval()
    {
        const QStringList ids{"a", "b", "c"};
        auto r = viewerAfterRemoval(ids, "b");
        QCOMPARE(r.nextId, QString("c"));
        QCOMPARE(r.direction, 1);
        r = viewerAfterRemoval(ids, "c");
        QCOMPARE(r.nextId, QString("b"));
        QCOMPARE(r.direction, -1);
        QVERIFY(viewerAfterRemoval({"a"}, "a").nextId.isEmpty());
        QVERIFY(viewerAfterRemoval(ids, "zz").nextId.isEmpty());
    }
    void names()
    {
        QCOMPARE(viewerDownloadName("123", "i1", "image/png"), QString("123.png"));
        QCOMPARE(viewerDownloadName("", "i1", "video/webm"), QString("i1.webm"));
        QCOMPARE(viewerDownloadName("5", "", "application/x-unknown"), QString("5"));
        QCOMPARE(viewerExternalUrl("7", "x"), QString("https://gelbooru.com/index.php?page=post&s=view&id=7"));
    }
    void qmlFacade()
    {
        ViewerLogic logic;
        const QVariantList posts{QVariantMap{{"id", "a"}}, QVariantMap{{"id", "b"}, {"remoteId", "9"}}};
        QCOMPARE(logic.indexOfId(posts, "b"), 1);
        QCOMPARE(logic.step(posts, "a", 1), 1);
        QCOMPARE(logic.afterRemoval(posts, "b").value("nextId").toString(), QString("a"));
        QCOMPARE(logic.downloadName(posts.at(1).toMap()), QString("9"));
    }
};

QTEST_GUILESS_MAIN(TstViewerNav)
#include "tst_viewernav.moc"
