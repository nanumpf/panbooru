#include "core/viewernav.h"
#include "viewerlogic.h"

#include <QJSEngine>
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
    void neighborsMatchStepUnblurred()
    {
        const auto post = [](const QString &id, bool blacklisted) {
            return QVariantMap{
                {"id", id}, {"blacklisted", blacklisted}, {"tags", QStringList{"x"}}};
        };
        const QVariantList posts{post("a", false), post("b", true), post("c", true),
                                 post("d", false), post("e", true)};
        QJSEngine engine;
        ViewerLogic logic;
        // A converted list, and a plain JS array as QML hands it over.
        const QJSValue converted = engine.toScriptValue(posts);
        const QJSValue array = engine.evaluate(QStringLiteral(
            R"([{id: "a", blacklisted: false}, {id: "b", blacklisted: true},
                {id: "c", blacklisted: true}, {id: "d", blacklisted: false},
                {id: "e", blacklisted: true}])"));
        QVERIFY(array.isArray());
        for (const QJSValue &jsPosts : {converted, array}) {
            for (const QVariantMap &revealed : {QVariantMap{}, QVariantMap{{"c", true}}}) {
                const QJSValue jsRevealed = engine.toScriptValue(revealed);
                for (const QString id : {"a", "b", "c", "d", "e", "zz"}) {
                    const QVariantMap n = logic.neighbors(jsPosts, id, jsRevealed);
                    QCOMPARE(n.value("previous").toInt(),
                             logic.stepUnblurred(posts, id, -1, revealed));
                    QCOMPARE(n.value("next").toInt(), logic.stepUnblurred(posts, id, 1, revealed));
                }
            }
        }
        // Not an array (no posts yet), or holes in it: no neighbors, no crash.
        const QVariantMap none = logic.neighbors(QJSValue(), "a", QJSValue());
        QCOMPARE(none.value("previous").toInt(), -1);
        QCOMPARE(none.value("next").toInt(), -1);
        const QJSValue holes = engine.evaluate(R"([{id: "a"}, null, {id: "c"}])");
        const QVariantList withHole{QVariantMap{{"id", "a"}}, QVariant(), QVariantMap{{"id", "c"}}};
        QCOMPARE(logic.neighbors(holes, "a", QJSValue()).value("next").toInt(),
                 logic.stepUnblurred(withHole, "a", 1, {}));
        QCOMPARE(logic.neighbors(holes, "c", QJSValue()).value("previous").toInt(),
                 logic.stepUnblurred(withHole, "c", -1, {}));
    }
    void swipeCloses()
    {
        ViewerLogic logic;
        QVERIFY(logic.swipeCloses(5, 150));
        QVERIFY(!logic.swipeCloses(5, 119));   // too short
        QVERIFY(!logic.swipeCloses(110, 150)); // diagonal
        QVERIFY(!logic.swipeCloses(0, -200));  // up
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
        QCOMPARE(viewerDownloadName("rule34.xxx:5", "x", "image/png"), QString("5.png"));
        QCOMPARE(viewerExternalUrl("7", "x"), QString("https://gelbooru.com/index.php?page=post&s=view&id=7"));
        QCOMPARE(viewerExternalUrl("rule34.xxx:7", "x"),
                 QString("https://rule34.xxx/index.php?page=post&s=view&id=7"));
    }
    void qmlFacade()
    {
        ViewerLogic logic;
        const QVariantList posts{QVariantMap{{"id", "a"}}, QVariantMap{{"id", "b"}, {"remoteId", "9"}}};
        QCOMPARE(logic.indexOfId(posts, "b"), 1);
        QCOMPARE(logic.step(posts, "a", 1), 1);
        QCOMPARE(logic.afterRemoval(posts, "b").value("nextId").toString(), QString("a"));
        // Past blurred posts, unless Show has shown them; only blurred ones left: none.
        const auto post = [](const char *id, bool blacklisted) {
            return QVariant(QVariantMap{{"id", id}, {"blacklisted", blacklisted}});
        };
        const QVariantList mixed{post("a", false), post("b", true), post("c", false), post("d", true)};
        QCOMPARE(logic.afterRemoval(mixed, "a").value("nextId").toString(), QString("c"));
        QCOMPARE(logic.afterRemoval(mixed, "a", {{"b", true}}).value("nextId").toString(), QString("b"));
        QCOMPARE(logic.afterRemoval(mixed, "c").value("nextId").toString(), QString("a"));
        QCOMPARE(logic.afterRemoval(mixed, "b").value("nextId").toString(), QString("c"));
        QCOMPARE(logic.afterRemoval({post("a", false), post("b", true)}, "a").value("nextId").toString(),
                 QString());
        QCOMPARE(logic.downloadName(posts.at(1).toMap()), QString("9"));
        // A drag-out names the file by the bare id, also for another booru's post.
        QCOMPARE(logic.shareName(QVariantMap{{"id", "safebooru.org:12"}}), QString("12"));
        QCOMPARE(logic.shareName(QVariantMap{{"id", "i1"}, {"remoteId", "rule34.xxx:5"},
                                             {"mediaType", "image/png"}}),
                 QString("5"));
        QCOMPARE(logic.shareName(posts.at(1).toMap()), QString("9"));
    }
    // A Multi-Booru tile keeps its first key as `id`; links and names are the acted copy's.
    void actedCopy()
    {
        ViewerLogic logic;
        const QVariantMap tile{
            {"id", "safebooru.org:12"}, {"actId", "7"}, {"mediaType", "image/png"}};
        QCOMPARE(logic.externalUrl(tile),
                 QString("https://gelbooru.com/index.php?page=post&s=view&id=7"));
        QCOMPARE(logic.downloadName(tile), QString("7.png"));
        QCOMPARE(logic.shareName(tile), QString("7"));
        QCOMPARE(logic.externalUrl(QVariantMap{{"id", "safebooru.org:12"}}),
                 QString("https://safebooru.org/index.php?page=post&s=view&id=12"));
        // The booru that link opens.
        QCOMPARE(logic.externalBooru(tile), QString("gelbooru"));
        QCOMPARE(logic.externalBooru(QVariantMap{{"id", "safebooru.org:12"}}),
                 QString("safebooru.org"));
        QCOMPARE(logic.externalBooru(QVariantMap{{"id", "item"}, {"remoteId", "tbib.org:3"}}),
                 QString("tbib.org"));
    }
};

QTEST_GUILESS_MAIN(TstViewerNav)
#include "tst_viewernav.moc"
