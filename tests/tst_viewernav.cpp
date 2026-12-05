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
    void stepsOverBlurredPosts()
    {
        const QStringList ids{"a", "b", "c", "d", "e"};
        const QSet<QString> blurred{"b", "c"};
        QCOMPARE(viewerStepSkipping(ids, blurred, "a", 1), 3);
        QCOMPARE(viewerStepSkipping(ids, blurred, "d", -1), 0);
        QCOMPARE(viewerStepSkipping(ids, blurred, "a", 2), 4);
        // Opened explicitly on a blurred post: stepping still leaves the others out.
        QCOMPARE(viewerStepSkipping(ids, blurred, "b", 1), 3);
        QCOMPARE(viewerStepSkipping(ids, blurred, "b", -1), 0);
        // Nothing unblurred in that direction.
        QCOMPARE(viewerStepSkipping(ids, QSet<QString>{"d", "e"}, "c", 1), -1);
        QCOMPARE(viewerStepSkipping(ids, blurred, "a", -1), -1);
        QCOMPARE(viewerStepSkipping(ids, blurred, "zz", 1), -1);
        QCOMPARE(viewerStepSkipping(ids, blurred, "a", 0), -1);
        // Nothing skipped: the same as viewerStep.
        for (const QString &id : ids)
            for (int delta : {-1, 1})
                QCOMPARE(viewerStepSkipping(ids, {}, id, delta), viewerStep(ids, id, delta));
    }
    void stopsOnRevealedPosts()
    {
        const auto post = [](const QString &id, bool blacklisted) {
            return QVariantMap{{"id", id}, {"blacklisted", blacklisted}};
        };
        const QVariantList posts{post("a", false), post("b", true), post("c", true),
                                 post("d", false)};
        ViewerLogic logic;
        QCOMPARE(logic.stepUnblurred(posts, "a", 1, {}), 3);
        // "c" was shown with Show on the page: no longer blurred, so it is not skipped.
        const QVariantMap revealed{{"c", true}};
        QCOMPARE(logic.stepUnblurred(posts, "a", 1, revealed), 2);
        QCOMPARE(logic.stepUnblurred(posts, "d", -1, revealed), 2);
        QVERIFY(logic.isBlurred(posts[1].toMap(), revealed));
        QVERIFY(!logic.isBlurred(posts[2].toMap(), revealed));
        QVERIFY(!logic.isBlurred(posts[0].toMap(), {}));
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
