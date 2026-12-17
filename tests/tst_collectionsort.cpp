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
            // Newest and Oldest order by upload date here (ids are not comparable between
            // boorus); the TypeScript original orders by id. See newestAndOldestUseUploadDate.
            const QString sort = c.value("sort").toString();
            if (sort == QLatin1String("Newest") || sort == QLatin1String("Oldest"))
                continue;
            const double seed = c.value("seed").isDouble()
                                    ? c.value("seed").toDouble()
                                    : (c.value("seedAbsent").toBool() ? 0.0 : std::nan(""));
            const QString actual =
                collectionOrder(c.value("sort").toString(), c.value("column").toString(), seed);
            QCOMPARE(actual, c.value("result").toString());
        }
    }

    void newestAndOldestUseUploadDate()
    {
        QVERIFY(collectionOrder("Newest", "t", 0).startsWith("saved_items.posted_at desc"));
        QCOMPARE(collectionOrder("Newest", "t", 0),
                 QString("saved_items.posted_at desc, cast(saved_items.remote_id as integer) desc, "
                         "saved_items.id desc"));
        QCOMPARE(collectionOrder("Oldest", "t", 0),
                 QString("saved_items.posted_at asc, cast(saved_items.remote_id as integer) asc, "
                         "saved_items.id asc"));
    }
};

QTEST_APPLESS_MAIN(TstCollectionSort)
#include "tst_collectionsort.moc"
