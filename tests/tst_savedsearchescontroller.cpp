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

    void invalidInput()
    {
        TestBackend tb;
        SavedSearchesController saved(tb.backend.get());
        QVERIFY(!await([&](auto cb) { saved.createSaved({{"type", "nonsense"}, {"query", "x"}}, cb); }).ok);
        QVERIFY(!await([&](auto cb) { saved.setCover("nope", {QVariant()}, cb); }).ok);
    }
};

QTEST_MAIN(TstSavedSearchesController)
#include "tst_savedsearchescontroller.moc"
