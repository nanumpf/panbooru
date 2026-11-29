#include <QtTest>

#include "core/progress.h"
#include "vectorutil.h"

using namespace panbooru::core;

class TstProgress : public QObject
{
    Q_OBJECT

private slots:
    void matchesTypeScript_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const QJsonArray cases = vectors::load("progress").value("cases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases)
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void matchesTypeScript()
    {
        QFETCH(QJsonObject, testCase);
        ExplorationView view = viewFromJson(testCase.value("view").toObject());
        QCOMPARE(positionOf(view), qint64(testCase.value("position").toDouble()));
        QCOMPARE(advancedFurthest(view), qint64(testCase.value("advanced").toDouble()));
        const auto post = furthestPost(view);
        VERIFY_SAME(post ? QJsonValue(*post) : QJsonValue(), testCase.value("furthestPost"));

        const auto progress = progressOf(view);
        const QJsonValue expected = testCase.value("progress");
        QCOMPARE(progress.has_value(), expected.isObject());
        if (!progress)
            return;
        const QJsonObject want = expected.toObject();
        QCOMPARE(progress->furthest, qint64(want.value("furthest").toDouble()));
        QCOMPARE(progress->total, qint64(want.value("total").toDouble()));
        QCOMPARE(progress->known, want.value("known").toBool());
        QCOMPARE(progress->percent, want.value("percent").toInt());

        const ProgressText text = progressText(*progress);
        const QJsonObject wantText = testCase.value("text").toObject();
        QCOMPARE(text.count, wantText.value("count").toString());
        QCOMPARE(text.hasTotal, wantText.value("total").isString());
        QCOMPARE(text.total, wantText.value("total").toString());
        QCOMPARE(text.title, wantText.value("title").toString());
    }

    // --- native additions (no TypeScript counterpart) ---

    void trackedFurthestOnlyAdvancesWhileTracking()
    {
        ExplorationView view;
        view.posts = QJsonArray{QJsonObject{{"id", "a"}}, QJsonObject{{"id", "b"}},
                                QJsonObject{{"id", "c"}}};
        view.mode = ViewMode::Viewer;
        view.postId = QStringLiteral("c");
        view.furthest = 1;
        QCOMPARE(trackedFurthest(view, true), qint64(3));
        QCOMPARE(trackedFurthest(view, false), qint64(1));

        // Moving back never lowers the frontier.
        view.postId = QStringLiteral("a");
        view.furthest = 2;
        QCOMPARE(trackedFurthest(view, true), qint64(2));

        // Not tracking and no frontier yet: nothing.
        view.furthest.reset();
        QCOMPARE(trackedFurthest(view, false), qint64(0));
    }

    void viewedPostIsTheOpenLoadedPost()
    {
        ExplorationView view;
        view.posts = QJsonArray{QJsonObject{{"id", "a"}}, QJsonObject{{"id", "b"}}};
        view.postId = QStringLiteral("b");
        QCOMPARE(viewedPostId(view), std::nullopt); // gallery mode
        view.mode = ViewMode::Viewer;
        QCOMPARE(viewedPostId(view), std::optional<QString>("b"));
        view.postId = QStringLiteral("gone");
        QCOMPARE(viewedPostId(view), std::nullopt);
    }

    void leftAndReviewedTitle()
    {
        Progress known{312, 477, true, 65};
        QCOMPARE(progressLeft(known), std::optional<qint64>(165));
        QCOMPARE(reviewedTitle(known), QStringLiteral("312 of 477 reviewed · 165 left"));

        Progress done{477, 477, true, 100};
        QCOMPARE(progressLeft(done), std::optional<qint64>(0));

        Progress unknown{40, 40, false, 100};
        QCOMPARE(progressLeft(unknown), std::nullopt);
        QCOMPARE(reviewedTitle(unknown), QStringLiteral("40 reviewed"));
    }
};

QTEST_APPLESS_MAIN(TstProgress)
#include "tst_progress.moc"
