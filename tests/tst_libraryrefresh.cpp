#include <QtTest>

#include "core/libraryrefresh.h"
#include "vectorutil.h"

using namespace panbooru::core;

class TstLibraryRefresh : public QObject
{
    Q_OBJECT

private slots:
    void matchesTypeScript_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        for (const QJsonValue &item : vectors::load("libraryrefresh").value("cases").toArray())
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void matchesTypeScript()
    {
        QFETCH(QJsonObject, testCase);
        JobChangeTracker tracker;
        int index = 0;
        for (const QJsonValue &item : testCase.value("steps").toArray()) {
            const QJsonObject step = item.toObject();
            const QJsonObject poll = step.value("poll").toObject();
            if (poll.contains("failure")) {
                // A failed or thrown poll never reaches the tracker.
                QVERIFY(!step.value("reload").toBool());
                ++index;
                continue;
            }
            QList<JobChangeTracker::Entry> entries;
            const QJsonObject data = poll.value("data").toObject();
            for (const char *list : {"jobs", "imports"})
                for (const QJsonValue &entry : data.value(QLatin1String(list)).toArray())
                    entries.push_back({entry.toObject().value("id").toString(),
                                    entry.toObject().value("state").toString()});
            QVERIFY2(tracker.update(entries) == step.value("reload").toBool(),
                     qPrintable(QStringLiteral("poll %1").arg(index)));
            ++index;
        }
    }
};

QTEST_APPLESS_MAIN(TstLibraryRefresh)
#include "tst_libraryrefresh.moc"
