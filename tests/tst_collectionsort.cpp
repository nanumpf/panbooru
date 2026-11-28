#include <QtTest>
#include <cmath>

#include "core/collectionsort.h"
#include "vectorutil.h"

using namespace panbooru::core;

class TstCollectionSort : public QObject
{
    Q_OBJECT

private slots:
    void sortsMatch()
    {
        QCOMPARE(collectionSorts(),
                 vectors::strings(vectors::load("collectionsort").value("sorts")));
    }

    void parseMatches()
    {
        const QJsonArray cases = vectors::load("collectionsort").value("parse").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases) {
            const QJsonObject c = item.toObject();
            const QString value = c.value("value").toString();
            const QString actual = c.contains("fallback")
                                       ? collectionSort(value, c.value("fallback").toString())
                                       : collectionSort(value);
            QCOMPARE(actual, c.value("result").toString());
        }
    }

    void orderMatches()
    {
        const QJsonArray cases = vectors::load("collectionsort").value("order").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases) {
            const QJsonObject c = item.toObject();
            const double seed = c.value("seed").isDouble()
                                    ? c.value("seed").toDouble()
                                    : (c.value("seedAbsent").toBool() ? 0.0 : std::nan(""));
            const QString actual =
                collectionOrder(c.value("sort").toString(), c.value("column").toString(), seed);
            QCOMPARE(actual, c.value("result").toString());
        }
    }
};

QTEST_APPLESS_MAIN(TstCollectionSort)
#include "tst_collectionsort.moc"
