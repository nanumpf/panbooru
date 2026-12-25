#include <QtTest>
#include <limits>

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
            // Random has its own order here, since the original's seed changed next to nothing. See
            // randomKeysAreStable and tst_collectionrandom.
            const QString sort = c.value("sort").toString();
            if (sort == QLatin1String("Newest") || sort == QLatin1String("Oldest") ||
                sort == QLatin1String("Random"))
                continue;
            const QString actual = collectionOrder(sort, c.value("column").toString());
            QCOMPARE(actual, c.value("result").toString());
        }
    }

    void newestAndOldestUseUploadDate()
    {
        QVERIFY(collectionOrder("Newest", "t").startsWith("saved_items.posted_at desc"));
        QCOMPARE(collectionOrder("Newest", "t"),
                 QString("saved_items.posted_at desc, cast(saved_items.remote_id as integer) desc, "
                         "saved_items.id desc"));
        QCOMPARE(collectionOrder("Oldest", "t"),
                 QString("saved_items.posted_at asc, cast(saved_items.remote_id as integer) asc, "
                         "saved_items.id asc"));
    }

    // Fixed values, computed apart from the C++ code: a seed must give the same order on every
    // platform and in every version.
    void randomKeysAreStable()
    {
        const QString id = "5f8c1c5e-0d3b-4c53-9b0e-1f0f5b6c7d8e";
        QCOMPARE(randomOrderKey("", 0), 0x48218226ff3cd4bfULL);
        QCOMPARE(randomOrderKey(id, 0), 0xfd00994f3293b0d5ULL);
        QCOMPARE(randomOrderKey(id, 1), 0x2cf7a6baecbcc8caULL);
        QCOMPARE(randomOrderKey("5f8c1c5e-0d3b-4c53-9b0e-1f0f5b6c7d8f", 1), 0x156a2905f6c4c641ULL);
        QCOMPARE(randomOrderKey("item-a", -3), 0x84f2ebb3d8f4ea7fULL);
        QCOMPARE(randomOrderKey("item-a", std::numeric_limits<qint64>::max()), 0x7ad2c41215ddca6eULL);
    }
};

QTEST_APPLESS_MAIN(TstCollectionSort)
#include "tst_collectionsort.moc"
