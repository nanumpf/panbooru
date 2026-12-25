// The viewer's tag panel asks the booru of the post it shows (ViewerSupport).

#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backend/source/gelbooruclient.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"
#include "viewersupport.h"

#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QUrlQuery>
#include <QtTest>
#include <utility>

using namespace panbooru::backend;

namespace
{
QUrlQuery queryOf(const FakeRequest &r)
{
    return QUrlQuery(QUrl(QString::fromUtf8(r.target)).query());
}

/// Gelbooru knows "sky" as general (100 posts) and "cloud" as an artist (3 posts); safebooru.org
/// knows "sky" as a character (7 posts) and "cloud" as general (9 posts).
FakeResponse answer(const FakeRequest &r)
{
    const QUrlQuery q = queryOf(r);
    if (q.hasQueryItem("json")) {
        const QHash<QString, QPair<int, int>> known{{"sky", {0, 100}}, {"cloud", {1, 3}}};
        QJsonArray tags;
        for (const QString &name :
             q.queryItemValue("names", QUrl::FullyDecoded).split(' ', Qt::SkipEmptyParts))
            if (known.contains(name))
                tags.append(QJsonObject{{"id", 1},
                                        {"name", name},
                                        {"type", known.value(name).first},
                                        {"count", known.value(name).second},
                                        {"ambiguous", 0}});
        return FakeResponse::json(
            200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", tags.size()}}},
                                           {"tag", tags}})
                     .toJson(QJsonDocument::Compact));
    }
    const QString name = q.queryItemValue("name", QUrl::FullyDecoded);
    const QHash<QString, QPair<int, int>> known{{"sky", {4, 7}}, {"cloud", {0, 9}}};
    QByteArray body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><tags type=\"array\">";
    if (known.contains(name))
        body += QStringLiteral("<tag type=\"%1\" count=\"%2\" name=\"%3\" ambiguous=\"false\" "
                               "id=\"1\"/>")
                    .arg(known.value(name).first)
                    .arg(known.value(name).second)
                    .arg(name)
                    .toUtf8();
    FakeResponse xml;
    xml.add("Content-Type", "text/xml");
    xml.body = body + "</tags>";
    return xml;
}
} // namespace

class TstViewerSupport : public QObject
{
    Q_OBJECT

    static bool addBooru(TestBackend &tb, FakeHttpServer &server, const QString &id)
    {
        for (const auto &profile : panbooru::core::knownBoorus()) {
            if (profile.id != id)
                continue;
            if (!runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray()).ok)
                return false;
            qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
                ->setTestHostOverride(profile.apiHost, QUrl(server.baseUrl()));
            return true;
        }
        return false;
    }

    static QVariantMap meta(ViewerSupport &viewer, const QString &name, const QString &postKey)
    {
        return viewer.tagMeta({name}, postKey).value(name).toMap();
    }

private slots:
    void tagsComeFromThePostsBooru()
    {
        TestBackend tb;
        FakeHttpServer server(answer);
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        QVERIFY(addBooru(tb, server, "safebooru.org"));
        ViewerSupport viewer(tb.backend.get());
        QSignalSpy changed(&viewer, &ViewerSupport::tagsChanged);

        // The same name on two boorus: two lookups, each booru's category and count.
        viewer.ensureTags({"sky"}, "safebooru.org:7000100");
        QVERIFY(changed.wait(5000));
        viewer.ensureTags({"sky"}, "15358368");
        QVERIFY(changed.wait(5000));
        QCOMPARE(meta(viewer, "sky", "safebooru.org:7000100").value("category").toString(),
                 QString("character"));
        QCOMPARE(meta(viewer, "sky", "safebooru.org:7000100").value("count").toDouble(), 7.0);
        QCOMPARE(meta(viewer, "sky", "15358368").value("category").toString(), QString("general"));
        QCOMPARE(meta(viewer, "sky", "15358368").value("count").toDouble(), 100.0);
        QCOMPARE(server.requests().size(), 2);
        QVERIFY(queryOf(server.requests().at(0)).hasQueryItem("name"));
        QVERIFY(queryOf(server.requests().at(1)).hasQueryItem("json"));

        // A post without a key, or from a source that is no booru, is Gelbooru's (as before).
        QCOMPARE(meta(viewer, "sky", "").value("count").toDouble(), 100.0);
        QCOMPARE(meta(viewer, "sky", "archive:5").value("count").toDouble(), 100.0);
        QVERIFY(viewer.tagMeta({"sky"}, "rule34.xxx:1").isEmpty()); // not asked there yet

        // A count the booru doesn't know shows no number: once Gelbooru knows "cloud", the other
        // booru takes Gelbooru's category without asking and has no count of its own.
        viewer.ensureTags({"cloud"}, "15358368");
        QVERIFY(changed.wait(5000));
        viewer.ensureTags({"cloud"}, "safebooru.org:7000100");
        QVERIFY(changed.wait(5000));
        QCOMPARE(meta(viewer, "cloud", "15358368").value("count").toDouble(), 3.0);
        const QVariantMap other = meta(viewer, "cloud", "safebooru.org:7000100");
        QCOMPARE(other.value("category").toString(), QString("artist"));
        QVERIFY(other.contains("count"));
        QVERIFY(other.value("count").isNull());
    }

    /// Rule34.xxx tells a post's tags in one request: the panel asks no name on its own.
    void postTagsInOneRequest()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &r) {
            if (queryOf(r).queryItemValue("fields") != "tag_info")
                return FakeResponse::json(500, "");
            const QJsonArray info{QJsonObject{{"tag", "sky"}, {"type", "tag"}, {"count", 70}},
                                  QJsonObject{{"tag", "ann"}, {"type", "artist"}, {"count", 3}}};
            return FakeResponse::json(
                200, QJsonDocument(QJsonArray{QJsonObject{{"id", 9}, {"tag_info", info}}})
                         .toJson(QJsonDocument::Compact));
        });
        QVERIFY(addBooru(tb, server, "rule34.xxx"));
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").userId, "7"));
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").apiKey, "k"));
        ViewerSupport viewer(tb.backend.get());
        QSignalSpy changed(&viewer, &ViewerSupport::tagsChanged);
        viewer.ensureTags({"sky", "ann"}, "rule34.xxx:9");
        QVERIFY(changed.wait(5000));
        QCOMPARE(meta(viewer, "sky", "rule34.xxx:9").value("category").toString(),
                 QString("general"));
        QCOMPARE(meta(viewer, "ann", "rule34.xxx:9").value("count").toDouble(), 3.0);
        QCOMPARE(server.requests().size(), 1);
        QCOMPARE(queryOf(server.requests().at(0)).queryItemValue("id"), QString("9"));
    }

    // G145: a lookup that failed for some names says so. Those are asked again at the next post,
    // also when others of the post's tags were already known.
    void tagsOfAFailedLookupAreAskedAgain_data()
    {
        QTest::addColumn<QString>("booru");
        QTest::addColumn<QString>("post");
        QTest::newRow("gelbooru") << "gelbooru" << "15358368";
        QTest::newRow("safebooru") << "safebooru.org" << "safebooru.org:7000100";
    }

    void tagsOfAFailedLookupAreAskedAgain()
    {
        QFETCH(QString, booru);
        QFETCH(QString, post);
        TestBackend tb;
        // The first request fails; from then on "ann" is an artist.
        bool failed = false;
        FakeHttpServer server([&failed](const FakeRequest &r) {
            if (!std::exchange(failed, true))
                return FakeResponse::json(500, "");
            if (queryOf(r).hasQueryItem("json"))
                return FakeResponse::json(200, R"({"@attributes":{"count":1},"tag":[{"id":1,)"
                                               R"("name":"ann","type":1,"count":3,"ambiguous":0}]})");
            FakeResponse xml;
            xml.add("Content-Type", "text/xml");
            xml.body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><tags type=\"array\"><tag type=\"1\" "
                       "count=\"3\" name=\"ann\" ambiguous=\"false\" id=\"1\"/></tags>";
            return xml;
        });
        auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        fetcher->setBackoff(1, 1);
        if (booru == "gelbooru")
            fetcher->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        else
            QVERIFY(addBooru(tb, server, booru));
        tb.backend->db().runBlocking([&booru](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert into source_tags (source, name, category, count, fetched_at) values "
                      "(?, 'sky', 'general', 100, ?)");
            q.addBindValue(booru);
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            QVERIFY(q.exec());
        });

        ViewerSupport viewer(tb.backend.get());
        viewer.ensureTags({"sky", "ann"}, post);
        QTRY_VERIFY(failed);
        // Each further post with the tag asks for it, once the failed lookup is over.
        const auto nextPost = [&] {
            viewer.ensureTags({"sky", "ann"}, post);
            return meta(viewer, "ann", post).value("category").toString();
        };
        QTRY_COMPARE(nextPost(), QString("artist"));
        QCOMPARE(meta(viewer, "ann", post).value("count").toDouble(), 3.0);
        QCOMPARE(meta(viewer, "sky", post).value("category").toString(), QString("general"));
    }

    void actsOnTheActedCopy()
    {
        TestBackend tb;
        ViewerSupport viewer(tb.backend.get());
        QCOMPARE(viewer.actId({{"id", "5"}}), QString("5"));
        QCOMPARE(viewer.actId({{"id", "5"}, {"actId", ""}}), QString("5"));
        QCOMPARE(viewer.actId({{"id", "safebooru.org:9"}, {"actId", "5"}}), QString("5"));
        QCOMPARE(viewer.actId({}), QString());

        QJSEngine engine;
        const QJSValue posts = engine.evaluate(QStringLiteral(
            "[{id: '1'}, {id: 'safebooru.org:9', actId: '5'}, null, {id: 'tbib.org:3'}]"));
        QCOMPARE(viewer.actIds(posts), (QStringList{"1", "5", "tbib.org:3"}));
        QCOMPARE(viewer.actIds(engine.toScriptValue(QVariantList{
                     QVariantMap{{"id", "2"}, {"actId", "safebooru.org:4"}}})),
                 QStringList{"safebooru.org:4"});
        QVERIFY(viewer.actIds(QJSValue()).isEmpty());
    }

    // A tile first shown from safebooru.org whose better copy is Gelbooru's: Gelbooru's notes.
    void notesComeFromTheActedCopy()
    {
        TestBackend tb;
        FakeHttpServer gelbooru([](const FakeRequest &) {
            FakeResponse r;
            r.add("Content-Type", "text/xml");
            r.body = "<notes type=\"array\"></notes>";
            return r;
        });
        FakeHttpServer safebooru(answer);
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(gelbooru.baseUrl()));
        QVERIFY(addBooru(tb, safebooru, "safebooru.org"));
        QJSEngine engine;
        ViewerSupport viewer(tb.backend.get());
        QJSEngine::setObjectOwnership(&viewer, QJSEngine::CppOwnership);
        const QJSValue js = engine.newQObject(&viewer);
        QVERIFY(js.isQObject());
        QVERIFY(qjsEngine(&viewer));
        const QJSValue done = engine.evaluate("(function () { answered = true; })");
        viewer.notes({{"id", "safebooru.org:9"}, {"actId", "5"}}, done);
        QTRY_VERIFY(engine.globalObject().property("answered").toBool());
        QCOMPARE(gelbooru.requests().size(), 1);
        QVERIFY(gelbooru.requests().first().target.contains("s=note"));
        QCOMPARE(queryOf(gelbooru.requests().first()).queryItemValue("post_id"), QString("5"));
        QCOMPARE(safebooru.requests().size(), 0);
    }

    // The size of a saved original is looked up on a database thread. The callback, a QML function,
    // stays on the GUI thread: the engine's value storage is not thread-safe, and freeing a value on
    // another thread crashed the viewer later on.
    void sizeCallbackStaysOnItsThread()
    {
        TestBackend tb;
        ViewerSupport support(tb.backend.get());
        QJSEngine engine;
        engine.evaluate("var calls = 0; function size(bytes) { if (bytes === -1) ++calls; }");
        const QJSValue size = engine.evaluate("size");
        constexpr int count = 4000;
        QList<QJSValue> churn;
        for (int i = 0; i < count; ++i) {
            support.probeSize("/api/media/i:none", size);
            churn.append(engine.newObject());
            if (churn.size() > 300)
                churn.clear();
            if (i % 50 == 0)
                QCoreApplication::processEvents();
        }
        QTRY_COMPARE(engine.evaluate("calls").toInt(), count);
    }
};

QTEST_MAIN(TstViewerSupport)
#include "tst_viewersupport.moc"
