#include "librarytestutil.h"
#include "savedsearchescontroller.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstSavedSearchesController : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { panbooru::app::setAppBackend(nullptr); }

    void lifecycle()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        SavedSearchesController saved;
        QSignalSpy content(&saved, &SavedSearchesController::contentChanged);

        const QVariantMap body{{"query", "blue_sky"}, {"type", "search"}, {"name", "Sky"}};
        const Result created = await([&](auto cb) { saved.create(body, cb); });
        QVERIFY(created.ok);
        const QString id = created.data.toObject().value("id").toString();
        QVERIFY(!id.isEmpty());

        // Follows Backend::changed("saved") without a refresh call.
        QTRY_COMPARE(saved.savedSearches().size(), 1);
        QVERIFY(content.count() >= 1);
        QCOMPARE(saved.model()->rowCount(), 1);
        QCOMPARE(saved.model()->get(0).value("name").toString(), QString("Sky"));

        // The same search again is a conflict.
        QCOMPARE(await([&](auto cb) { saved.create(body, cb); }).code, QString("CONFLICT"));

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

    void invalidInput()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        SavedSearchesController saved;
        QVERIFY(!await([&](auto cb) { saved.create({{"type", "nonsense"}, {"query", "x"}}, cb); }).ok);
        QVERIFY(!await([&](auto cb) { saved.setCover("nope", {QVariant()}, cb); }).ok);
    }
};

QTEST_MAIN(TstSavedSearchesController)
#include "tst_savedsearchescontroller.moc"
