#include "backend/net/gelboorufetcher.h"
#include "backendaccess.h"
#include "backend/source/booruregistry.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"
#include "sourcecontroller.h"

#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJSEngine>
#include <QSignalSpy>
#include <QtTest>

using namespace panbooru::backend;

namespace
{
QByteArray fixture(const QString &name)
{
    QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/fixtures/gelbooru/" + name);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", qPrintable(name));
    return f.readAll();
}
} // namespace

class TstSourceController : public QObject
{
    Q_OBJECT

    static void attach(TestBackend &tb, FakeHttpServer &server)
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
    }

private slots:
    void searchDeliversPostsAndTotal()
    {
        TestBackend tb;
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        const int token = c.search("video", 0, QVariantList{"General", "Sensitive"});
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.at(0).at(0).toInt(), token);
        QVERIFY(spy.at(0).at(1).toBool());
        QCOMPARE(spy.at(0).at(2).toList().size(), 2);
        QCOMPARE(spy.at(0).at(3).toDouble(), 14684182.0);
        const QByteArray target = server.requests().first().target;
        QVERIFY(target.contains("explicit"));
        QVERIFY(!server.requests().first().has("origin"));
    }

    void searchFinishedNamesDroppedMd5s()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse xml;
            xml.add("Content-Type", "text/xml");
            QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath()
                    + "/fixtures/boorus/safebooru.org/posts.xml");
            if (!f.open(QIODevice::ReadOnly))
                qFatal("missing fixture");
            xml.body = f.readAll();
            return xml;
        });
        const auto profile = [] {
            for (const auto &p : panbooru::core::knownBoorus())
                if (p.id == "safebooru.org")
                    return p;
            return panbooru::core::BooruProfile();
        }();
        QVERIFY(runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray()).ok);
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride(profile.apiHost, QUrl(server.baseUrl()));
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        c.search("sky", 0, QVariant(), panbooru::core::BlacklistList{{"lake"}, {}},
                 "safebooru.org");
        QVERIFY(spy.wait(5000));
        QVERIFY(spy.at(0).at(1).toBool());
        QCOMPARE(spy.at(0).at(2).toList().size(), 2);
        QCOMPARE(spy.at(0).at(7).toMap().value("dropped").toList(),
                 QVariantList{"4ab23bae20ed743e137af8213e9a4ab5"});
        QCOMPARE(spy.at(0).at(2).toList().first().toMap().value("md5").toString(),
                 QString("44b684d3e13469bfcaefe087bf43983c"));
    }

    void cancelledSearchNeverAnswers()
    {
        TestBackend tb;
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        const int stale = c.search("a", 0);
        c.cancel(stale);
        const int fresh = c.search("b", 0);
        QVERIFY(spy.wait(5000));
        QTest::qWait(200);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toInt(), fresh);
    }

    // A matched search cancelled while its tag is looked up: no signal, no second search. The
    // lookup goes on for the search that replaced it.
    void cancelledWhileHeldSearchesNoMore()
    {
        TestBackend tb;
        bool hold = true;
        FakeHttpServer server([&hold](const FakeRequest &r) {
            FakeResponse out;
            out.add("Content-Type", "text/xml");
            if (r.target.contains("s=tag")) {
                out.hold = hold;
                out.body = r.target.contains("name=hatsune_miku")
                               ? "<tags type=\"array\"><tag type=\"4\" count=\"5\" "
                                 "name=\"hatsune_miku\" id=\"1\"/></tags>"
                               : "<tags type=\"array\"></tags>";
            } else {
                out.body = "<posts count=\"0\" offset=\"0\"></posts>";
            }
            return out;
        });
        for (const auto &profile : panbooru::core::knownBoorus())
            if (profile.id == "safebooru.org") {
                QVERIFY(runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray()).ok);
                qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
                    ->setTestHostOverride(profile.apiHost, QUrl(server.baseUrl()));
            }
        const auto searches = [&server] {
            QList<QByteArray> out;
            for (const FakeRequest &r : server.requests())
                if (r.target.contains("s=post"))
                    out << r.target;
            return out;
        };
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        const auto search = [&c] {
            return c.searchMatched("hatsune-miku", 0, QVariant(), {}, "safebooru.org");
        };
        const int stale = search();
        QTRY_COMPARE(server.held(), 1);
        QTRY_COMPARE(searches().size(), 1);
        c.cancel(stale);
        const int fresh = search();
        QTRY_COMPARE(searches().size(), 2);
        hold = false;
        server.release();
        QTRY_COMPARE(spy.size(), 1);
        QTest::qWait(300);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.first().first().toInt(), fresh);
        QVERIFY(spy.first().at(1).toBool());
        QCOMPARE(searches().size(), 3); // two as typed, one with the match
        QVERIFY(searches().last().contains("hatsune_miku"));
    }

    void failedSearchReportsNotOk()
    {
        TestBackend tb;
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(400, "{}"); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::searchFinished);
        c.search("x", 0);
        QVERIFY(spy.wait(5000));
        QVERIFY(!spy.at(0).at(1).toBool());
    }

    void suggestIgnoresShortAndSupersedes()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("autocomplete.json"));
        });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy spy(&c, &SourceController::suggestionsReady);
        c.suggest("1girl -h");
        QVERIFY(spy.wait(2000));
        QCOMPARE(spy.at(0).at(1).toList().size(), 0);
        QVERIFY(server.requests().isEmpty());
        spy.clear();
        c.suggest("ha");
        const int latest = c.suggest("hat");
        QVERIFY(spy.wait(5000));
        QTest::qWait(200);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toInt(), latest);
        QVERIFY(!spy.at(0).at(1).toList().isEmpty());
    }

    void booruErrorsAreNotRetried()
    {
        TestBackend tb;
        FakeHttpServer server(
            [](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy search(&c, &SourceController::searchFinished);
        QElapsedTimer timer;
        timer.start();
        const int token = c.search("a", 0, QVariant(), "safebooru.org"); // never added
        QVERIFY(search.wait(5000));
        QVERIFY2(timer.elapsed() < 2000, "BOORU_UNAVAILABLE is not retried");
        QCOMPARE(search.at(0).at(0).toInt(), token);
        QVERIFY(!search.at(0).at(1).toBool());
        QCOMPARE(search.at(0).at(5).toString(), QString("BOORU_UNAVAILABLE"));

        QSignalSpy count(&c, &SourceController::countFinished);
        c.countPosts("a", QVariant(), "safebooru.org");
        QVERIFY(count.wait(5000));
        QVERIFY(!count.at(0).at(1).toBool());

        QSignalSpy bounds(&c, &SourceController::dateBoundsFinished);
        c.dateBounds("2024-05-01", "2024-05-02", "safebooru.org");
        QVERIFY(bounds.wait(5000));
        QVERIFY(!bounds.at(0).at(1).toBool());
        QCOMPARE(bounds.at(0).at(3).toString(), QString("BOORU_UNAVAILABLE"));

        QSignalSpy tags(&c, &SourceController::tagsFinished);
        c.lookupTags({"sky"}, "safebooru.org");
        QVERIFY(tags.wait(5000));
        QVERIFY(!tags.at(0).at(1).toBool());

        QSignalSpy suggestions(&c, &SourceController::suggestionsReady);
        c.suggest("sky", "safebooru.org");
        QVERIFY(!suggestions.wait(300)); // a failed lookup suggests nothing
        QVERIFY(server.requests().isEmpty());

        // The same calls without a booru stay Gelbooru's.
        c.search("a", 0);
        QVERIFY(search.wait(5000));
        QVERIFY(search.at(1).at(1).toBool());
        QCOMPARE(search.at(1).at(5).toString(), QString());
        QCOMPARE(server.requests().size(), 1);
    }

    // G145: a lookup that failed for some of its names says which, so that QML doesn't remember
    // those as unknown tags.
    void tagCategoriesNamesTheUnanswered()
    {
        TestBackend tb;
        int status = 403;
        FakeHttpServer server([&status](const FakeRequest &) {
            return FakeResponse::json(
                status, status == 200 ? R"({"tag": [{"id": 1, "name": "ann", "count": 3, "type": 1}]})" : "");
        });
        attach(tb, server);
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert into source_tags (source, name, category, count, fetched_at) values "
                      "('gelbooru', 'sky', 'general', 100, ?)");
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            QVERIFY(q.exec());
        });
        QJSEngine engine;
        SourceController c(tb.backend.get());
        QJSEngine::setObjectOwnership(&c, QJSEngine::CppOwnership);
        engine.globalObject().setProperty("source", engine.newQObject(&c));
        // What QML does with the reply.
        const QJSValue ask = engine.evaluate(
            "answers = []; (() => source.tagCategories(['sky', 'ann', 'nobody'], r => answers.push("
            "[r.ok, r.categories.sky, r.categories.ann, r.unanswered.indexOf('sky') < 0, "
            "r.unanswered.indexOf('ann') < 0, r.unanswered.indexOf('nobody') < 0].join(' ')), ''))");
        QVERIFY2(ask.isCallable(), qPrintable(ask.toString()));
        const auto answers = [&] { return engine.evaluate("answers.join('|')").toString(); };
        QVERIFY(!ask.call().isError());
        QTRY_COMPARE(answers(), QString("true general  true false false"));
        status = 200;
        QVERIFY(!ask.call().isError());
        QTRY_COMPARE(answers(), QString("true general  true false false|true general artist true true true"));
    }

    void postById()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("post-single.json"));
        });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QSignalSpy post(&c, &SourceController::postFinished);
        c.post("15358368");
        QVERIFY(post.wait(5000));
        QVERIFY(post.at(0).at(1).toBool());
        QVERIFY(!post.at(0).at(3).toMap().value("id").toString().isEmpty());
    }

    // G110: a conflict names the search that is saved already, so that it can be removed.
    void savingASavedSearchNamesIt()
    {
        TestBackend tb;
        SourceController c(tb.backend.get());
        QSignalSpy saved(&c, &SourceController::saveSearchFinished);
        const QVariantMap body{{"query", "sky"}, {"type", "search"}, {"name", "Sky"}};
        c.saveSearch(body);
        QTRY_COMPARE(saved.count(), 1);
        QVERIFY(saved.at(0).at(0).toBool());
        const QString id = saved.at(0).at(3).toString();
        QVERIFY(!id.isEmpty());
        c.saveSearch(body);
        QTRY_COMPARE(saved.count(), 2);
        QVERIFY(saved.at(1).at(2).toBool());
        QCOMPARE(saved.at(1).at(3).toString(), id);
    }

    void rateLimitStartsClear()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) { return FakeResponse::json(200, "{}"); });
        attach(tb, server);
        SourceController c(tb.backend.get());
        QVERIFY(!c.rateLimited());
        c.refreshStatus();
        QTest::qWait(200);
        QVERIFY(!c.rateLimited());
        QCOMPARE(c.retryAfterMs(), 0);
    }
};

QTEST_MAIN(TstSourceController)
#include "tst_sourcecontroller.moc"
