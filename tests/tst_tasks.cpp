#include <QtTest>

#include "core/numberformat.h"
#include "core/tasks.h"
#include "vectorutil.h"

using namespace panbooru::core;

namespace
{

QJsonValue number(const std::optional<int> &value)
{
    return value ? QJsonValue(*value) : QJsonValue();
}

} // namespace

class TstTasks : public QObject
{
    Q_OBJECT

    static QJsonObject vec() { return vectors::load("tasks"); }

private slots:
    void formatBytesMatches()
    {
        const QJsonArray cases = vec().value("formatBytes").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases) {
            const QJsonObject c = item.toObject();
            QCOMPARE(formatBytes(c.value("value").toDouble()), c.value("result").toString());
        }
    }

    void formatCountMatches()
    {
        for (const QJsonValue &item : vec().value("formatCount").toArray()) {
            const QJsonObject c = item.toObject();
            QCOMPARE(formatCount(c.value("value").toDouble()), c.value("result").toString());
        }
    }

    void transfersMatch()
    {
        for (const QJsonValue &item : vec().value("transfers").toArray()) {
            const QJsonObject c = item.toObject();
            std::optional<DownloadTransfer> transfer;
            if (c.value("transfer").isObject()) {
                const QJsonObject t = c.value("transfer").toObject();
                transfer =
                    DownloadTransfer{t.value("loaded").toDouble(), t.value("total").toDouble(),
                                     t.value("bytesPerSecond").toDouble()};
            }
            VERIFY_SAME(number(transferPercent(transfer)), c.value("percent"));
            if (transfer)
                QCOMPARE(transferDetail(*transfer), c.value("detail").toString());
        }
    }

    void importsMatch_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        int i = 0;
        for (const QJsonValue &item : vec().value("importCases").toArray()) {
            const QJsonObject task = item.toObject().value("task").toObject();
            QTest::newRow(qPrintable(
                QStringLiteral("%1 %2/%3 %4 %5 %6/%7/%8")
                    .arg(i++)
                    .arg(task.value("state").toString(), task.value("operation").toString(),
                         task.value("source").toString(), task.value("stage").toString())
                    .arg(task.value("addedCount").toDouble())
                    .arg(task.value("examined").toDouble(-1))
                    .arg(task.value("total").toDouble(-1))))
                << item.toObject();
        }
    }

    void importsMatch()
    {
        QFETCH(QJsonObject, testCase);
        const ImportTask task = importTaskFromJson(testCase.value("task"));
        QCOMPARE(importActive(task), testCase.value("active").toBool());
        QCOMPARE(importRunning(task), testCase.value("running").toBool());
        QCOMPARE(importTitle(task), testCase.value("title").toString());
        QCOMPARE(importVisited(task), testCase.value("visited").toDouble());
        VERIFY_SAME(number(importProgress(task)), testCase.value("progress"));
        QCOMPARE(importCount(task), testCase.value("count").toString());
        QCOMPARE(importDetail(task), testCase.value("detail").toString());
        // `importDetail` joins these parts; the parts the UI shows carry no separator.
        const ImportDetailParts parts = importDetailParts(task);
        QVERIFY(!parts.text.contains(QChar(0x00B7)) && !parts.end.contains(QChar(0x00B7)));
        QCOMPARE(importShort(task), testCase.value("short").toString());
        QCOMPARE(importState(task), testCase.value("state").toString());
    }

    void jobsMatch()
    {
        for (const QJsonValue &item : vec().value("jobs").toArray()) {
            const QJsonObject c = item.toObject();
            QCOMPARE(jobActive(downloadJobFromJson(c.value("job"))), c.value("active").toBool());
        }
    }

    void failuresMatch()
    {
        for (const QJsonValue &item : vec().value("failures").toArray()) {
            const QJsonObject c = item.toObject();
            const QString error = c.value("error").toString();
            QCOMPARE(importFailure(error), c.value("import").toString());
            QCOMPARE(downloadFailure(error), c.value("download").toString());
        }
    }

    void snapshotsParse()
    {
        for (const QJsonValue &item : vec().value("snapshots").toArray()) {
            const QJsonObject c = item.toObject();
            const TaskSnapshot snapshot = taskSnapshotFromJson(c.value("data"));
            const QJsonObject expected = c.value("expected").toObject();
            QCOMPARE(snapshot.jobs.size(), expected.value("jobs").toArray().size());
            QCOMPARE(snapshot.imports.size(), expected.value("imports").toArray().size());
            QCOMPARE(snapshot.transfer.has_value(), expected.value("transfer").isObject());
            if (snapshot.transfer)
                QCOMPARE(snapshot.transfer->bytesPerSecond,
                         expected.value("transfer").toObject().value("bytesPerSecond").toDouble());
        }
    }

    void jsNumberStrings()
    {
        QCOMPARE(jsNumberString(1e21), QString("1e+21"));
        QCOMPARE(jsNumberString(123456789012), QString("123456789012"));
        QCOMPARE(jsNumberString(1.5), QString("1.5"));
        QCOMPARE(jsNumberString(-1e-7), QString("-1e-7"));
        QCOMPARE(jsNumberString(0.000001), QString("0.000001"));
        QCOMPARE(jsNumberString(1e-6 / 10), QString("1e-7"));
        QCOMPARE(jsNumberString(100), QString("100"));
        QCOMPARE(jsNumberString(1.2345e25), QString("1.2345e+25"));
        QCOMPARE(jsNumberString(0), QString("0"));
        QCOMPARE(jsNumberString(0.1 + 0.2), QString("0.30000000000000004"));
        QCOMPARE(toFixedJs(2.5, 0), QString("3"));
        QCOMPARE(toFixedJs(1.005, 2), QString("1.00"));
        QCOMPARE(toFixedJs(100.5, 0), QString("101"));
        QCOMPARE(toFixedJs(0.125, 2), QString("0.13"));
    }
};

QTEST_APPLESS_MAIN(TstTasks)
#include "tst_tasks.moc"
