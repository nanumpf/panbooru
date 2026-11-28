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
};

QTEST_APPLESS_MAIN(TstProgress)
#include "tst_progress.moc"
