#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/tagmeta.h"

#include <cmath>

using namespace panbooru::core;

namespace
{

QJsonObject loadVectors()
{
    QFile file(QStringLiteral(VECTORS_DIR "/tagmeta.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QStringList stringsOf(const QJsonArray &array)
{
    QStringList out;
    for (const QJsonValue &value : array)
        out.append(value.toString());
    return out;
}

QList<TagRow> rowsOf(const QJsonArray &array)
{
    QList<TagRow> rows;
    for (const QJsonValue &value : array) {
        const QJsonObject o = value.toObject();
        rows.push_back({o.value("name").toString(), o.value("category").toString(),
                     o.value("count").toDouble()});
    }
    return rows;
}

} // namespace

class TstTagMeta : public QObject
{
    Q_OBJECT

private slots:
    // Mirrors the "reports hits and misses" case of tag-meta.spec.ts.
    void reportsHitsAndMisses()
    {
        TagMetaCache cache;
        cache.write({{"cache_hit", "artist", 7}});
        const auto read = cache.read({"cache_hit", "cache_miss"});
        QCOMPARE(read.size(), 1);
        QCOMPARE(read.value("cache_hit"), (TagMeta{"artist", 7}));
        QCOMPARE(cache.missing({"cache_hit", "cache_miss", ""}), QStringList{"cache_miss"});
    }

    // Mirrors "fetches only uncached names" / "skips the network when everything is cached".
    void fetchesOnlyUncached()
    {
        TagMetaCache cache;
        cache.write({{"only_known", "copyright", 3}});
        const auto batches = cache.planFetch({"only_known", "only_new"});
        QCOMPARE(batches, (QList<QStringList>{{"only_new"}}));
        QVERIFY(cache.planFetch({"only_known"}).isEmpty());
    }

    // Mirrors "partial overlap" and the failure/retry case: finishing a batch without
    // writing leaves names uncached so a later call plans them again.
    void partialOverlapAndRetry()
    {
        TagMetaCache cache;
        QCOMPARE(cache.planFetch({"part_a"}), (QList<QStringList>{{"part_a"}}));
        QVERIFY(cache.hasInflight({"part_a", "part_b"}));
        QCOMPARE(cache.planFetch({"part_a", "part_b"}), (QList<QStringList>{{"part_b"}}));
        cache.finishBatch({"part_a"});
        QCOMPARE(cache.planFetch({"part_a"}), (QList<QStringList>{{"part_a"}}));
        cache.write({{"part_a", "character", 1}});
        cache.finishBatch({"part_a"});
        QVERIFY(cache.planFetch({"part_a"}).isEmpty());
    }

    void planningMatchesTypeScript()
    {
        const QJsonArray scenarios = loadVectors().value("planning").toArray();
        QVERIFY(!scenarios.isEmpty());
        for (const QJsonValue &value : scenarios) {
            const QJsonObject s = value.toObject();
            TagMetaCache cache;
            cache.write(rowsOf(s.value("cached").toArray()));
            QList<QStringList> actual;
            for (const QJsonValue &call : s.value("calls").toArray())
                actual += cache.planFetch(stringsOf(call.toArray()));
            QList<QStringList> expected;
            for (const QJsonValue &batch : s.value("batches").toArray())
                expected.append(stringsOf(batch.toArray()));
            QVERIFY2(actual == expected, qPrintable(s.value("name").toString()));
        }
    }

    void readsMatchTypeScript()
    {
        TagMetaCache cache;
        cache.write({{"r_hit", "artist", 7}, {"", "artist", 1}});
        for (const QJsonValue &value : loadVectors().value("reads").toArray()) {
            const QJsonObject c = value.toObject();
            const QStringList names = stringsOf(c.value("names").toArray());
            const auto read = cache.read(names);
            QCOMPARE(read.size(), c.value("read").toObject().size());
            QCOMPARE(cache.missing(names), stringsOf(c.value("missing").toArray()));
        }
    }

    void groupingMatchesTypeScript()
    {
        const QJsonArray cases = loadVectors().value("grouping").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            QHash<QString, TagMeta> known;
            const QJsonObject knownJson = c.value("known").toObject();
            for (auto it = knownJson.begin(); it != knownJson.end(); ++it) {
                // JSON turns NaN into null; treat as non-finite.
                const QJsonValue count = it.value().toObject().value("count");
                known.insert(it.key(), {it.value().toObject().value("category").toString(),
                                        count.isNull() ? std::nan("") : count.toDouble()});
            }
            const QList<TagGroup> groups = groupTags(stringsOf(c.value("names").toArray()), known);
            const QJsonArray expected = c.value("result").toArray();
            const QString name = c.value("name").toString();
            QVERIFY2(groups.size() == expected.size(), qPrintable(name));
            for (int g = 0; g < groups.size(); ++g) {
                const QJsonObject eg = expected[g].toObject();
                QCOMPARE(groups[g].category, eg.value("category").toString());
                QCOMPARE(groups[g].label, eg.value("label").toString());
                const QJsonArray tags = eg.value("tags").toArray();
                QStringList actualNames;
                for (const GroupedTag &tag : groups[g].tags)
                    actualNames.append(tag.name);
                QVERIFY2(
                    actualNames == stringsOf([&] {
                        QJsonArray n;
                        for (const QJsonValue &t : tags)
                            n.append(t.toObject().value("name"));
                        return n;
                    }()),
                    qPrintable(name + " " + groups[g].category + ": " + actualNames.join(",")));
                for (int t = 0; t < tags.size(); ++t) {
                    const QJsonObject et = tags[t].toObject();
                    QCOMPARE(groups[g].tags[t].display, et.value("display").toString());
                    QCOMPARE(groups[g].tags[t].count.has_value(), !et.value("count").isNull());
                    if (groups[g].tags[t].count)
                        QCOMPARE(*groups[g].tags[t].count, et.value("count").toDouble());
                }
            }
        }
    }

    void requestAndResponseJson()
    {
        QCOMPARE(QString::fromUtf8(tagsRequestBody({"a", "b_c"})),
                 QStringLiteral("{\"names\":[\"a\",\"b_c\"]}"));
        const auto rows =
            parseTagsResponse(R"({"data":{"tags":[{"name":"x","category":"artist","count":5}]}})");
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0].category, QStringLiteral("artist"));
        QVERIFY(parseTagsResponse("garbage").isEmpty());
        QVERIFY(parseTagsResponse(R"({"data":{}})").isEmpty());
    }

    void displayNames()
    {
        QCOMPARE(tagDisplayName("long_hair_blue"), QStringLiteral("long hair blue"));
        QCOMPARE(tagGroupOrder().size(), 6);
        QCOMPARE(tagGroupOrder().first().first, QStringLiteral("artist"));
    }
};

QTEST_APPLESS_MAIN(TstTagMeta)
#include "tst_tagmeta.moc"
