#include "librarytestutil.h"
#include "savedsearchescontroller.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstSavedSearchesController : public QObject
{
    Q_OBJECT

private slots:

    void lifecycle()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        QSignalSpy content(&saved, &SavedSearchesController::contentChanged);

        const QVariantMap body{{"query", "blue_sky"}, {"type", "search"}, {"name", "Sky"}};
        const Result created = await([&](auto cb) { saved.createSaved(body, cb); });
        QVERIFY(created.ok);
        const QString id = created.data.toObject().value("id").toString();
        QVERIFY(!id.isEmpty());

        // Follows Backend::changed("saved") without a refresh call.
        QTRY_COMPARE(saved.savedSearches().size(), 1);
        QVERIFY(content.count() >= 1);
        QCOMPARE(saved.model()->rowCount(), 1);
        QCOMPARE(saved.model()->get(0).value("name").toString(), QString("Sky"));

        // The same search again is a conflict.
        QCOMPARE(await([&](auto cb) { saved.createSaved(body, cb); }).code, QString("CONFLICT"));

        const Result match = await([&](auto cb) { saved.match({{"query", "blue_sky"}}, cb); });
        QVERIFY(match.ok);
        QCOMPARE(match.data.toObject().value("id").toString(), id);

        const Result opened = await([&](auto cb) { saved.open(id, cb); });
        QCOMPARE(opened.data.toObject().value("exploration").toObject().value("query").toString(),
                 QString("blue_sky"));

        QVERIFY(await([&](auto cb) { saved.update(id, {{"name", "Sky 2"}}, cb); }).ok);
        QTRY_COMPARE(saved.model()->get(0).value("name").toString(), QString("Sky 2"));
        QVERIFY(await([&](auto cb) { saved.update(id, {{"type", "artist"}}, cb); }).ok);
        QTRY_COMPARE(saved.model()->get(0).value("type").toString(), QString("artist"));

        const Result page = await([&](auto cb) { saved.loadPage(cb); });
        QVERIFY(page.ok);
        QCOMPARE(page.data.toObject().value("savedSearches").toArray().size(), 1);

        QVERIFY(await([&](auto cb) { saved.remove(id, cb); }).ok);
        QTRY_VERIFY(saved.savedSearches().isEmpty());
        QCOMPARE(await([&](auto cb) { saved.open(id, cb); }).code, QString("NOT_FOUND"));
    }

    void sameSearchOnTwoBoorus()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        const Result gelbooru = await([&](auto cb) { saved.createSaved({{"query", "sky"}}, cb); });
        QVERIFY(gelbooru.ok);
        const QVariantMap other{{"query", "sky"}, {"booru", "rule34.xxx"}};
        const Result rule34 = await([&](auto cb) { saved.createSaved(other, cb); });
        QVERIFY2(rule34.ok, qPrintable(rule34.message));
        const QString gelbooruId = gelbooru.data.toObject().value("id").toString();
        const QString rule34Id = rule34.data.toObject().value("id").toString();
        QVERIFY(gelbooruId != rule34Id);
        QCOMPARE(gelbooru.data.toObject().value("booru").toString(), QString("gelbooru"));
        QCOMPARE(rule34.data.toObject().value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(await([&](auto cb) { saved.createSaved(other, cb); }).code, QString("CONFLICT"));

        const auto matchId = [&](const QVariantMap &applied) {
            const Result r = await([&](auto cb) { saved.match(applied, cb); });
            return r.ok ? r.data.toObject().value("id").toString() : QStringLiteral("error");
        };
        QCOMPARE(matchId({{"query", "sky"}}), gelbooruId);
        QCOMPARE(matchId({{"query", "sky"}, {"booru", "gelbooru"}}), gelbooruId);
        QCOMPARE(matchId({{"query", "sky"}, {"booru", "rule34.xxx"}}), rule34Id);
        QCOMPARE(matchId({{"query", "sky"}, {"booru", "safebooru.org"}}), QString());

        QTRY_COMPARE(saved.savedSearches().size(), 2);
        QStringList boorus;
        for (int row = 0; row < saved.model()->rowCount(); ++row)
            boorus << saved.model()->get(row).value("booru").toString();
        boorus.sort();
        QCOMPARE(boorus, (QStringList{"gelbooru", "rule34.xxx"}));
        QVERIFY(!await([&](auto cb) { saved.createSaved({{"query", "x"}, {"booru", 5}}, cb); }).ok);
    }

    void booruIsNormalized()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        const Result mixed = await([&](auto cb) {
            saved.createSaved({{"query", "sky"}, {"booru", " Rule34.XXX "}}, cb);
        });
        QVERIFY2(mixed.ok, qPrintable(mixed.message));
        QCOMPARE(mixed.data.toObject().value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(await([&](auto cb) {
                     saved.createSaved({{"query", "sky"}, {"booru", "rule34.xxx"}}, cb);
                 }).code,
                 QString("CONFLICT"));
        QCOMPARE(await([&](auto cb) {
                     saved.createSaved({{"query", "sky"}, {"booru", "GELBOORU"}}, cb);
                 }).data.toObject().value("booru").toString(),
                 QString("gelbooru"));
        for (const QString &odd : {QString("https://rule34.xxx"), QString("rule34.xxx:443"),
                                   QString("rule34.xxx/index.php"), QString("localhost"),
                                   QString("user@rule34.xxx")}) {
            const Result r = await([&](auto cb) {
                saved.createSaved({{"query", "sky"}, {"booru", odd}}, cb);
            });
            QCOMPARE(r.code, QString("BAD_REQUEST"));
            QCOMPARE(r.message, QString("Booru is invalid"));
        }
    }

    void openingKeepsTheBooru()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        const Result rule34 = await([&](auto cb) {
            saved.createSaved({{"query", "sky"}, {"booru", "rule34.xxx"}}, cb);
        });
        const Result gelbooru = await([&](auto cb) { saved.createSaved({{"query", "sky"}}, cb); });
        const auto exploration = [&](const Result &created) {
            const QString id = created.data.toObject().value("id").toString();
            return await([&](auto cb) { saved.open(id, cb); })
                .data.toObject()
                .value("exploration")
                .toObject();
        };
        QCOMPARE(exploration(rule34).value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(exploration(gelbooru).value("booru").toString(), QString("gelbooru"));
    }

    void multiBooruSearchesAreTheirOwn()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        const Result single = await([&](auto cb) { saved.createSaved({{"query", "sky"}}, cb); });
        QVERIFY(single.ok);
        const QString singleId = single.data.toObject().value("id").toString();
        QCOMPARE(single.data.toObject().value("multi").toBool(), false);
        QVERIFY(single.data.toObject().value("leftOut").toArray().isEmpty());

        const QVariantMap multiBody{{"query", "sky"}, {"multi", true}};
        const Result multi = await([&](auto cb) { saved.createSaved(multiBody, cb); });
        QVERIFY(multi.ok);
        const QString multiId = multi.data.toObject().value("id").toString();
        QVERIFY(multiId != singleId);
        QCOMPARE(multi.data.toObject().value("multi").toBool(), true);
        QCOMPARE(multi.data.toObject().value("booru").toString(), QString("gelbooru"));
        QCOMPARE(await([&](auto cb) { saved.createSaved(multiBody, cb); }).code,
                 QString("CONFLICT"));

        // Boorus left out are part of the search, in any order, normalized.
        const QVariantMap left{{"query", "sky"},
                               {"multi", true},
                               {"leftOut", QStringList{"safebooru.org", " Rule34.XXX ", "nope!"}}};
        const Result withLeft = await([&](auto cb) { saved.createSaved(left, cb); });
        QVERIFY(withLeft.ok);
        const QString leftId = withLeft.data.toObject().value("id").toString();
        QCOMPARE(withLeft.data.toObject().value("leftOut").toArray(),
                 (QJsonArray{"rule34.xxx", "safebooru.org"}));
        const auto matchId = [&](const QVariantMap &body) {
            const Result r = await([&](auto cb) { saved.match(body, cb); });
            return r.data.isNull() ? QString() : r.data.toObject().value("id").toString();
        };
        QCOMPARE(matchId({{"query", "sky"}}), singleId);
        QCOMPARE(matchId({{"query", "sky"}, {"multi", true}}), multiId);
        QCOMPARE(matchId({{"query", "sky"}, {"multi", true},
                          {"leftOut", QStringList{"rule34.xxx", "safebooru.org"}}}),
                 leftId);
        QCOMPARE(matchId({{"query", "sky"}, {"multi", true},
                          {"leftOut", QStringList{"rule34.xxx"}}}),
                 QString());
        // Boorus left out mean nothing without Multi-Booru.
        QCOMPARE(matchId({{"query", "sky"}, {"leftOut", QStringList{"rule34.xxx"}}}), singleId);
        QCOMPARE(matchId({{"query", "sky"}, {"booru", "rule34.xxx"}, {"multi", true}}), QString());

        // Opening gives the state back; the model has the roles.
        const auto exploration = [&](const QString &id) {
            return await([&](auto cb) { saved.open(id, cb); })
                .data.toObject()
                .value("exploration")
                .toObject();
        };
        QCOMPARE(exploration(leftId).value("multi").toBool(), true);
        QCOMPARE(exploration(leftId).value("leftOut").toArray(),
                 (QJsonArray{"rule34.xxx", "safebooru.org"}));
        QCOMPARE(exploration(leftId).value("booru").toString(), QString("gelbooru"));
        QCOMPARE(exploration(singleId).value("multi").toBool(), false);
        QCOMPARE(exploration(singleId).value("leftOut").toArray().size(), 0);
        QTRY_COMPARE(saved.model()->rowCount(), 3);
        int multis = 0;
        for (int row = 0; row < saved.model()->rowCount(); ++row)
            multis += saved.model()->get(row).value("multi").toBool() ? 1 : 0;
        QCOMPARE(multis, 2);

        // The booru column holds the booru alone; Multi-Booru has its own columns.
        QStringList rows;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select booru, multi, left_out from saved_searches order by multi, left_out");
            while (q.next())
                rows << q.value(0).toString() + "/" + q.value(1).toString() + "/" +
                            q.value(2).toString();
        });
        QCOMPARE(rows, (QStringList{"gelbooru/0/", "gelbooru/1/", "gelbooru/1/rule34.xxx,safebooru.org"}));
        QVERIFY(!await([&](auto cb) { saved.createSaved({{"query", "x"}, {"multi", "yes"}}, cb); }).ok);
    }

    // G65: the posts offered for a cover carry post keys, "<booru>:<id>" on any booru but Gelbooru,
    // and a cover of them is saved.
    void coverTakesPostsOfAnyBooru()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        const Result created = await([&](auto cb) {
            saved.createSaved({{"query", "sky"}, {"booru", "safebooru.org"}}, cb);
        });
        QVERIFY(created.ok);
        const QString id = created.data.toObject().value("id").toString();
        const Result cover = await([&](auto cb) {
            saved.setCover(id, {"safebooru.org:555", QVariant(), QVariant(), QVariant()}, {}, cb);
        });
        QVERIFY2(cover.ok, qPrintable(cover.message));
        QCOMPARE(cover.data.toObject().value("cover").toObject().value("slots").toArray().first()
                     .toObject().value("itemId").toString(),
                 QString("safebooru.org:555"));
    }

    void invalidInput()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        QVERIFY(!await([&](auto cb) { saved.createSaved({{"type", "nonsense"}, {"query", "x"}}, cb); }).ok);
        QVERIFY(!await([&](auto cb) { saved.setCover("nope", {QVariant()}, {}, cb); }).ok);
    }
};

QTEST_MAIN(TstSavedSearchesController)
#include "tst_savedsearchescontroller.moc"
