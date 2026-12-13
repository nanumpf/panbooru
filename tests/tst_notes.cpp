#include "backend/net/gelboorufetcher.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/gelboorunotes.h"
#include "backend/library/notesstore.h"
#include "backend/library/itemstore.h"
#include "librarytestutil.h"
#include "fakehttpserver.h"
#include "svccall.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrlQuery>
#include <QtTest>

using namespace panbooru::backend;
namespace library = panbooru::backend::library;

namespace
{
QByteArray fixture(const QString &name)
{
    QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/fixtures/gelbooru/" + name);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", qPrintable(name));
    return f.readAll();
}

FakeResponse xml(int status, const QByteArray &body)
{
    FakeResponse r;
    r.status = status;
    r.headers = {{"Content-Type", "text/xml;charset=UTF-8"}};
    r.body = body;
    return r;
}

QUrlQuery queryOf(const FakeRequest &r)
{
    return QUrlQuery(QString::fromLatin1(r.target.mid(r.target.indexOf('?') + 1)));
}

const QString kKey = QStringLiteral("KEYSECRET9f8e7d6c5b4a");
const QString kUser = QStringLiteral("uid424242");
} // namespace

class TstNotes : public QObject
{
    Q_OBJECT

    static void attach(TestBackend &tb, FakeHttpServer &server)
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
    }
    static void saveCreds(TestBackend &tb)
    {
        const auto r = svc::saveSettings(svc::be(tb), QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QVERIFY2(r.ok, qPrintable(r.message));
    }
    static UpstreamResult requestNotes(TestBackend &tb)
    {
        UpstreamResult out;
        bool done = false;
        GelbooruClient client(*tb.backend);
        client.requestXml({{"s", "note"}, {"q", "index"}, {"post_id", "15465356"}}, &client,
                          [&](UpstreamResult r) {
                              out = r;
                              done = true;
                          });
        if (!QTest::qWaitFor([&] { return done; }, 5000))
            qFatal("requestXml never answered");
        return out;
    }

private slots:
    void parsesNotes()
    {
        const auto notes = gelbooru::parseNotesXml(fixture("notes.xml"));
        QVERIFY(notes.has_value());
        QVERIFY(notes->size() >= 2);
        const gelbooru::Note &n = notes->at(0);
        QCOMPARE(n.id, QString("930128"));
        QCOMPARE(n.body, QString("<i>Naoto-kun!</i>"));
        QCOMPARE(n.x, 1202.0);
        QCOMPARE(n.y, 370.0);
        QCOMPARE(n.width, 107.0);
        QCOMPARE(n.height, 407.0);
        QCOMPARE(notes->at(1).body, QString("Salt & pepper!"));

        const QJsonArray json = gelbooru::notesToJson(*notes);
        const QJsonObject o = json.at(0).toObject();
        QCOMPARE(o.keys(), (QStringList{"body", "height", "id", "width", "x", "y"}));
        QCOMPARE(o.value("x").toDouble(), 1202.0);
    }

    void skipsInactiveAndEmpty()
    {
        const auto notes = gelbooru::parseNotesXml(fixture("notes.xml"));
        QVERIFY(notes.has_value());
        QCOMPARE(notes->size(), 2);
    }

    void emptyAndMalformed()
    {
        const auto empty = gelbooru::parseNotesXml(fixture("notes-empty.xml"));
        QVERIFY(empty.has_value());
        QVERIFY(empty->isEmpty());
        QVERIFY(!gelbooru::parseNotesXml("<html><body>nope</body></html>").has_value());
        QVERIFY(!gelbooru::parseNotesXml("{}").has_value());
        QVERIFY(!gelbooru::parseNotesXml("<notes><note x=\"1\"").has_value());
    }

    void postHasNotes()
    {
        auto post = [](const QJsonValue &hasNotes) {
            QJsonObject p{{"id", 1}, {"file_url", "https://img.gelbooru.com/a.jpg"}, {"tags", "a"}};
            if (!hasNotes.isUndefined())
                p.insert("has_notes", hasNotes);
            return gelbooru::normalizePosts(QJsonObject{{"post", QJsonArray{p}}}).first().json;
        };
        QCOMPARE(post("true").value("hasNotes"), QJsonValue(true));
        QCOMPARE(post("false").value("hasNotes"), QJsonValue(false));
        QCOMPARE(post(true).value("hasNotes"), QJsonValue(true));
        QVERIFY(!post(QJsonValue::Undefined).contains("hasNotes"));
    }

    void requestXmlWire()
    {
        TestBackend tb;
        int status = 200;
        QByteArray body = fixture("notes.xml");
        FakeHttpServer server([&](const FakeRequest &) { return xml(status, body); });
        attach(tb, server);
        saveCreds(tb);

        UpstreamResult r = requestNotes(tb);
        QVERIFY(r.ok);
        QCOMPARE(gelbooru::parseNotesXml(r.raw)->size(), 2);
        const QUrlQuery q = queryOf(server.requests().first());
        QCOMPARE(q.queryItemValue("s"), QString("note"));
        QCOMPARE(q.queryItemValue("post_id"), QString("15465356"));
        QCOMPARE(q.queryItemValue("user_id"), kUser);
        QCOMPARE(q.queryItemValue("api_key"), kKey);

        body = "{\"a\":1}";
        r = requestNotes(tb);
        QVERIFY(!r.ok);
        QCOMPARE(r.reason, UpstreamResult::Reason::Invalid);

        status = 401;
        body = "<error/>";
        r = requestNotes(tb);
        QVERIFY(!r.ok);
        QCOMPARE(r.reason, UpstreamResult::Reason::Auth);
    }
    void storeRoundTrip()
    {
        TestBackend tb;
        const QString item = makeItem(tb, "15465356", "a.png");
        QVERIFY(!item.isEmpty());
        const QJsonArray notes{QJsonObject{{"id", "1"}, {"x", 1}, {"y", 2}, {"width", 3}, {"height", 4}, {"body", "Hi"}}};
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QVERIFY(!library::storedNotes(db, item).has_value());
            QVERIFY(!library::storedNotes(db, "unknown").has_value());
            QVERIFY(library::storeNotes(db, item, notes, 1000));
            QCOMPARE(library::storedNotes(db, item), std::optional<QJsonArray>(notes));
            QCOMPARE(library::remoteIdOfItem(db, item), QString("15465356"));
            QCOMPARE(library::remoteIdOfItem(db, "unknown"), QString());
        });
        const QString other = makeItem(tb, "2", "b.png");
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QVERIFY(library::storeNotes(db, other, QJsonArray{}, 1000));
            QCOMPARE(library::storedNotes(db, other), std::optional<QJsonArray>(QJsonArray{}));
        });
    }

    void storeKeepsFirst()
    {
        TestBackend tb;
        const QString item = makeItem(tb, "3", "c.png");
        const QJsonArray first{QJsonObject{{"id", "1"}, {"body", "first"}}};
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QVERIFY(library::storeNotes(db, item, first, 1000));
            QVERIFY(library::storeNotes(db, item, QJsonArray{}, 2000));
            QCOMPARE(library::storedNotes(db, item), std::optional<QJsonArray>(first));
        });
    }

    void purgeDeletesNotes()
    {
        TestBackend tb;
        const QString item = makeItem(tb, "4", "d.png");
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QVERIFY(library::storeNotes(db, item, QJsonArray{QJsonObject{{"id", "1"}}}, 1000));
            QStringList paths;
            QVERIFY(library::removeMemberships(db, {{item, "favorite", {}}}, 1000, &paths));
        });
        // The removal expired at once (now = 1000), which purged the orphaned item.
        QTRY_COMPARE(svc::undoRemoval(svc::be(tb), "x").code, QString("NOT_FOUND"));
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QVERIFY(!library::storedNotes(db, item).has_value());
            QSqlQuery q(db);
            QVERIFY(q.exec("select count(*) from saved_items") && q.next());
            QCOMPARE(q.value(0).toInt(), 0);
        });
    }
};

QTEST_MAIN(TstNotes)
#include "tst_notes.moc"
