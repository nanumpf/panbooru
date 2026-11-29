#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/prefetch.h"

using namespace panbooru::core;

namespace
{

QJsonObject loadVectors()
{
    QFile file(QStringLiteral(VECTORS_DIR "/prefetch.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

std::optional<QString> optionalString(const QJsonValue &value)
{
    return value.isNull() ? std::nullopt : std::optional<QString>(value.toString());
}

QList<WarmRequest> requestsOf(const QJsonArray &array)
{
    QList<WarmRequest> out;
    for (const QJsonValue &value : array) {
        const QJsonObject o = value.toObject();
        out.push_back({o.value("method").toString(), o.value("url").toString()});
    }
    return out;
}

ViewerSize sizeOf(const QString &name)
{
    return name == "original" ? ViewerSize::Original : ViewerSize::Sample;
}

QString show(const QList<WarmRequest> &requests)
{
    QStringList lines;
    for (const WarmRequest &r : requests)
        lines.append(r.method + " " + r.url);
    return lines.join("\n");
}

} // namespace

class TstPrefetch : public QObject
{
    Q_OBJECT

private slots:
    // Mirrors prefetch.spec.ts.
    void warmsTravelDirectionFirstThenOneBehind()
    {
        QCOMPARE(neighborOffsets(1, 3), (QList<int>{1, 2, 3, -1}));
        QCOMPARE(neighborOffsets(-1, 3), (QList<int>{-1, -2, -3, 1}));
    }

    void matchesOldWindowWhenCountIsOne()
    {
        QCOMPARE(neighborOffsets(1, 1), (QList<int>{1, -1}));
        QCOMPARE(neighborOffsets(-1, 1), (QList<int>{-1, 1}));
    }

    void skipsNeighborsWhenCountIsZero() { QVERIFY(neighborOffsets(1, 0).isEmpty()); }

    void preloadCountDefaultsAndClamps()
    {
        QCOMPARE(QString::fromLatin1(preloadKey), QStringLiteral("panbooru-preload-count"));
        QCOMPARE(parsePreloadCount(std::nullopt), preloadDefault);
        QCOMPARE(parsePreloadCount(QStringLiteral("99")), preloadMax);
        QCOMPARE(parsePreloadCount(QStringLiteral("-2")), 0);
    }

    void constantsMatch()
    {
        const QJsonObject c = loadVectors().value("constants").toObject();
        QCOMPARE(QString::fromLatin1(preloadKey), c.value("preloadKey").toString());
        QCOMPARE(preloadDefault, c.value("preloadDefault").toInt());
        QCOMPARE(preloadMin, c.value("preloadMin").toInt());
        QCOMPARE(preloadMax, c.value("preloadMax").toInt());
        QCOMPARE(QString::fromLatin1(viewerSizeKey), c.value("viewerSizeKey").toString());
    }

    void offsetsMatch()
    {
        const QJsonArray cases = loadVectors().value("offsets").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            QList<int> expected;
            for (const QJsonValue &v : c.value("result").toArray())
                expected.append(v.toInt());
            QVERIFY2(neighborOffsets(c.value("direction").toDouble(),
                                     c.value("count").toDouble()) == expected,
                     qPrintable(QJsonDocument(c).toJson(QJsonDocument::Compact)));
        }
    }

    void preloadCountsMatch()
    {
        for (const QJsonValue &value : loadVectors().value("preload").toArray()) {
            const QJsonObject c = value.toObject();
            QVERIFY2(parsePreloadCount(optionalString(c.value("raw"))) == c.value("result").toInt(),
                     qPrintable(c.value("raw").toString("null")));
        }
    }

    void viewerSizesMatch()
    {
        for (const QJsonValue &value : loadVectors().value("sizes").toArray()) {
            const QJsonObject c = value.toObject();
            QVERIFY2(parseViewerSize(optionalString(c.value("raw"))) ==
                         sizeOf(c.value("result").toString()),
                     qPrintable(c.value("raw").toString("null")));
        }
    }

    void recipesAndBasesMatch()
    {
        for (const QJsonValue &value : loadVectors().value("recipes").toArray()) {
            const QJsonObject c = value.toObject();
            QCOMPARE(withRecipe(c.value("base").toString(), c.value("recipe").toString()),
                     c.value("result").toString());
        }
        const QJsonArray bases = loadVectors().value("bases").toArray();
        QVERIFY(!bases.isEmpty());
        for (const QJsonValue &value : bases) {
            const QJsonObject c = value.toObject();
            QCOMPARE(mediaBaseFor(c.value("id").toString(), c.value("mediaRef").toString(),
                                  c.value("library").toBool()),
                     c.value("result").toString());
        }
    }

    void warmMediaPlansMatch()
    {
        const QJsonArray cases = loadVectors().value("media").toArray();
        QVERIFY(cases.size() > 100);
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            const QList<WarmRequest> actual = warmMediaPlan(
                c.value("base").toString(), c.value("kind").toString(),
                c.value("mediaType").toString(), sizeOf(c.value("viewerSize").toString()));
            const QList<WarmRequest> expected = requestsOf(c.value("requests").toArray());
            QVERIFY2(
                actual == expected,
                qPrintable(QJsonDocument(c).toJson(QJsonDocument::Compact) + "\n" + show(actual)));
        }
    }

    void neighborPlansMatch()
    {
        const QJsonArray cases = loadVectors().value("plans").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            QList<PrefetchPost> posts;
            for (const QJsonValue &p : c.value("posts").toArray()) {
                const QJsonObject o = p.toObject();
                QStringList tags;
                for (const QJsonValue &t : o.value("tags").toArray())
                    tags.append(t.toString());
                posts.push_back({o.value("id").toString(), o.value("mediaRef").toString(),
                              o.value("kind").toString(), o.value("mediaType").toString(), tags});
            }
            const int count = parsePreloadCount(optionalString(c.value("preloadCount")));
            const QList<PostWarmPlan> plans = neighborPlan(
                posts, c.value("id").toString(), c.value("direction").toDouble(), count,
                c.value("library").toBool(), sizeOf(c.value("viewerSize").toString()));
            QList<WarmRequest> actual;
            for (const PostWarmPlan &plan : plans) {
                QVERIFY(!plan.tags.isEmpty());
                actual += plan.requests;
            }
            const QList<WarmRequest> expected = requestsOf(c.value("requests").toArray());
            QVERIFY2(actual == expected,
                     qPrintable(c.value("id").toString() + "\nactual:\n" + show(actual) +
                                "\nexpected:\n" + show(expected)));
        }
    }

    void warmedSetClaimsOnce()
    {
        WarmedSet warmed;
        const WarmRequest get{"GET", "/a"};
        const WarmRequest head{"HEAD", "/a"};
        QVERIFY(warmed.claim(get));
        QVERIFY(!warmed.claim(get));
        QVERIFY(warmed.claim(head));
        QCOMPARE(warmed.claimAll({get, {"GET", "/b"}, head}).size(), 1);
        warmed.clear();
        QVERIFY(warmed.claim(get));
    }
};

QTEST_APPLESS_MAIN(TstPrefetch)
#include "tst_prefetch.moc"
