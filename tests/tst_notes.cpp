#include "backend/net/gelboorufetcher.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/gelboorunotes.h"
#include "backend/source/booruregistry.h"
#include "core/booruprofile.h"
#include "backend/library/notesstore.h"
#include "backend/notes/notesservice.h"
#include "backend/library/itemstore.h"
#include "librarytestutil.h"
#include "libraryutil.h"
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
            QCOMPARE(library::postKeyOfItem(db, item), QString("15465356"));
            QCOMPARE(library::postKeyOfItem(db, "unknown"), QString());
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

private:
    /// Gelbooru stand-in: posts-notes.json for searches, notes.xml for post 15465356, an empty
    /// notes answer otherwise; `noteStatus` makes the notes endpoint fail.
    struct Upstream {
        int noteStatus = 200;
        int noteRequests = 0;
        std::unique_ptr<FakeHttpServer> server;
        Upstream()
        {
            server = std::make_unique<FakeHttpServer>([this](const FakeRequest &r) {
                const QUrlQuery q = queryOf(r);
                if (q.queryItemValue("s") == "note") {
                    ++noteRequests;
                    if (noteStatus != 200)
                        return xml(noteStatus, "<error/>");
                    return xml(200, q.queryItemValue("post_id") == "15465356"
                                        ? fixture("notes.xml")
                                        : fixture("notes-empty.xml"));
                }
                return FakeResponse::json(200, fixture("posts-notes.json"));
            });
        }
    };
    static void connect(TestBackend &tb, Upstream &up)
    {
        attach(tb, *up.server);
        saveCreds(tb);
    }
    /// The two posts of posts-notes.json as Explore hands them out (has notes, has none).
    static QJsonArray searched(TestBackend &tb)
    {
        const auto r = svc::search(svc::be(tb), QJsonObject{{"query", "translated"}});
        if (!r.ok)
            qFatal("search failed: %s", qPrintable(r.message));
        return r.data.toObject().value("posts").toArray();
    }
    static QString favorite(TestBackend &tb, const QJsonObject &post)
    {
        // As the app sends it (FavoritesController).
        const auto r = svc::addFavorite(svc::be(tb), panbooru::app::library::favoriteBody(post.toVariantMap()));
        if (!r.ok)
            qFatal("favorite failed: %s", qPrintable(r.message));
        return r.data.toObject().value("itemId").toString();
    }
    static std::optional<QJsonArray> stored(TestBackend &tb, const QString &item)
    {
        std::optional<QJsonArray> out;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) { out = library::storedNotes(db, item); });
        return out;
    }
    static QJsonArray notesOf(const Result &r) { return r.data.toObject().value("notes").toArray(); }

private slots:
    void remoteWithoutNotesSkipsRequest()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const auto r = svc::notes(svc::be(tb), QJsonObject{{"id", "1"}, {"hasNotes", false}});
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(notesOf(r).isEmpty());
        QCOMPARE(up.noteRequests, 0);
    }

    void remoteFetchesOnceThenCaches()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QJsonObject post{{"id", "15465356"}, {"hasNotes", true}};
        const auto first = svc::notes(svc::be(tb), post);
        QVERIFY2(first.ok, qPrintable(first.message));
        QCOMPARE(notesOf(first).size(), 2);
        QCOMPARE(notesOf(first).at(0).toObject().value("body").toString(), QString("<i>Naoto-kun!</i>"));
        QCOMPARE(notesOf(svc::notes(svc::be(tb), post)).size(), 2);
        QCOMPARE(up.noteRequests, 1);
    }

    void concurrentRequestsShareOneFetch()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        auto *notes = tb.svc<NotesService>();
        const QJsonObject post{{"id", "15465356"}, {"hasNotes", true}};
        Waiter a, b;
        notes->notes(post, a.cb());
        notes->notes(post, b.cb());
        QTRY_VERIFY(a.done() && b.done());
        QCOMPARE(notesOf(a.get()).size(), 2);
        QCOMPARE(notesOf(b.get()).size(), 2);
        QCOMPARE(up.noteRequests, 1);
    }

    void savedItemStoresAndWorksOffline()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QString item = makeItem(tb, "15465356", "a.png");
        const QJsonObject post{{"id", item}, {"remoteId", "15465356"},
                               {"mediaRef", "i:" + item}, {"hasNotes", true}};
        QCOMPARE(notesOf(svc::notes(svc::be(tb), post)).size(), 2);
        QCOMPARE(stored(tb, item)->size(), 2);
        up.noteStatus = 500;
        const auto again = svc::notes(svc::be(tb), post);
        QVERIFY2(again.ok, qPrintable(again.message));
        QCOMPARE(notesOf(again).size(), 2);
        QCOMPARE(up.noteRequests, 1);
    }

    // G107: the notes of a post whose item was purged since are asked for as for any other post.
    void purgedItemShowsThePostsNotes()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QJsonObject post{{"id", "15465356"}, {"mediaRef", "i:gone"}, {"hasNotes", true}};
        QCOMPARE(notesOf(svc::notes(svc::be(tb), post)).size(), 2);
        QCOMPARE(up.noteRequests, 1);
        QCOMPARE(svc::notes(svc::be(tb), QJsonObject{{"id", "gone"}, {"mediaRef", "i:gone"}}).code,
                 QString("NOT_FOUND"));
        tb.backend->setSafeMode(true); // never shown as General there
        QCOMPARE(svc::notes(svc::be(tb), post).code, QString("NOT_FOUND"));
    }

    void savedUnknownFetchesOnce()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QString item = makeItem(tb, "777", "b.png");
        // A library post: no hasNotes (the snapshot never had it).
        const QJsonObject post{{"id", item}, {"remoteId", "777"}, {"mediaRef", "i:" + item}};
        QVERIFY(notesOf(svc::notes(svc::be(tb), post)).isEmpty());
        QVERIFY(notesOf(svc::notes(svc::be(tb), post)).isEmpty());
        QCOMPARE(up.noteRequests, 1);
        QCOMPARE(stored(tb, item), std::optional<QJsonArray>(QJsonArray{}));
    }

    void fetchFailureStoresNothing()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QString item = makeItem(tb, "15465356", "c.png");
        const QJsonObject post{{"id", item}, {"remoteId", "15465356"}, {"mediaRef", "i:" + item}};
        up.noteStatus = 400; // Not a 5xx: that starts the fetcher's backoff.
        const auto failed = svc::notes(svc::be(tb), post);
        QVERIFY(!failed.ok);
        QVERIFY(!stored(tb, item).has_value());
        up.noteStatus = 200;
        QCOMPARE(notesOf(svc::notes(svc::be(tb), post)).size(), 2);
        QCOMPARE(stored(tb, item)->size(), 2);
    }

    void captureOnFavorite()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QJsonArray posts = searched(tb);
        QCOMPARE(posts.size(), 2);
        QCOMPARE(posts.at(0).toObject().value("hasNotes"), QJsonValue(true));
        const QString withNotes = favorite(tb, posts.at(0).toObject());
        QTRY_VERIFY(stored(tb, withNotes).has_value());
        QCOMPARE(stored(tb, withNotes)->size(), 2);
        QCOMPARE(up.noteRequests, 1);

        const QString without = favorite(tb, posts.at(1).toObject());
        QTRY_VERIFY(stored(tb, without).has_value());
        QVERIFY(stored(tb, without)->isEmpty());
        QCOMPARE(up.noteRequests, 1);
    }

    void captureFailureStoresNothing()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QJsonArray posts = searched(tb);
        up.noteStatus = 400;
        const QString item = favorite(tb, posts.at(0).toObject());
        QTRY_COMPARE(up.noteRequests, 1);
        QTest::qWait(50);
        QVERIFY(!stored(tb, item).has_value());
    }

    void otherSourceItemsHaveNoNotes()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QString item = makeItem(tb, "15465356", "o.png");
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("update saved_items set source = 'danbooru' where id = '" + item + "'"));
            QCOMPARE(library::postKeyOfItem(db, item), QString("danbooru:15465356"));
        });
        const QJsonObject post{{"id", item}, {"remoteId", "15465356"}, {"mediaRef", "i:" + item}};
        QVERIFY(notesOf(svc::notes(svc::be(tb), post)).isEmpty());
        QCOMPARE(up.noteRequests, 0);
        QVERIFY(!stored(tb, item).has_value());
    }
    // G34: the copy of a saved post's file on another booru says nothing about the saved post's own
    // notes.
    void anotherBoorusCopyDoesNotSettleTheNotes()
    {
        TestBackend tb;
        Upstream up;
        connect(tb, up);
        const QString item = makeItem(tb, "15465356", "a.png");
        // A search result of another booru whose file is the saved one, as the viewer sends it.
        svc::notes(svc::be(tb), QJsonObject{{"id", "rule34.xxx:5"},
                                            {"mediaRef", "i:" + item},
                                            {"hasNotes", false}});
        const auto r = svc::notes(svc::be(tb), QJsonObject{{"id", item},
                                                           {"remoteId", "15465356"},
                                                           {"mediaRef", "i:" + item}});
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(notesOf(r).size(), 2);
    }

    // G32: a safe workspace asks no booru but Gelbooru, for the notes of a saved post neither. A
    // normal one does so later.
    void safeWorkspaceAsksNoOtherBooruForNotes()
    {
        TestBackend tb;
        Upstream gel;
        connect(tb, gel);
        Upstream safe;
        for (const auto &p : panbooru::core::knownBoorus())
            if (p.id == "safebooru.org")
                QVERIFY(runOn(*tb.backend, &BooruRegistry::add, p, QByteArray()).ok);
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(safe.server->baseUrl()));
        const QString item = makeItem(tb, "15465356", "s.png"); // rated General
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("update saved_items set source = 'safebooru.org' where id = '" + item + "'"));
        });
        const QJsonObject post{{"id", item}, {"mediaRef", "i:" + item}};
        tb.backend->setSafeMode(true);
        svc::notes(svc::be(tb), post);
        QCOMPARE(safe.noteRequests, 0);
        tb.backend->setSafeMode(false);
        QCOMPARE(notesOf(svc::notes(svc::be(tb), post)).size(), 2);
        QCOMPARE(safe.noteRequests, 1);
    }

    // Another booru's posts ask that booru, by their own id; a post of a booru that is gone or
    // switched off has no notes and asks nothing.
    void otherBoorusAskTheirOwnSite()
    {
        TestBackend tb;
        Upstream gel;
        connect(tb, gel);
        Upstream safe;
        panbooru::core::BooruProfile profile;
        for (const auto &p : panbooru::core::knownBoorus())
            if (p.id == "safebooru.org")
                profile = p;
        QVERIFY(runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray()).ok);
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(safe.server->baseUrl()));

        const QJsonObject post{{"id", "safebooru.org:15465356"}, {"hasNotes", true}};
        const auto r = svc::notes(svc::be(tb), post);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(notesOf(r).size(), 2);
        QCOMPARE(safe.noteRequests, 1);
        QCOMPARE(gel.noteRequests, 0);
        QCOMPARE(queryOf(safe.server->requests().first()).queryItemValue("post_id"),
                 QString("15465356"));
        QVERIFY(!queryOf(safe.server->requests().first()).hasQueryItem("api_key"));

        // A saved item of that booru asks it too.
        const QString item = makeItem(tb, "15465356", "s.png");
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("update saved_items set source = 'safebooru.org' where id = '" + item + "'"));
        });
        const QJsonObject saved{{"id", item}, {"mediaRef", "i:" + item}, {"hasNotes", true}};
        QCOMPARE(notesOf(svc::notes(svc::be(tb), saved)).size(), 2);
        QCOMPARE(safe.noteRequests, 2);
        QCOMPARE(stored(tb, item)->size(), 2);

        // Switched off: no notes, no request, nothing stored.
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        const QString offItem = makeItem(tb, "777", "t.png");
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("update saved_items set source = 'safebooru.org' where id = '" + offItem + "'"));
        });
        for (const QJsonObject &p :
             {QJsonObject{{"id", "safebooru.org:5"}, {"hasNotes", true}},
              QJsonObject{{"id", "tbib.org:5"}, {"hasNotes", true}},
              QJsonObject{{"id", offItem}, {"mediaRef", "i:" + offItem}, {"hasNotes", true}}}) {
            const auto off = svc::notes(svc::be(tb), p);
            QVERIFY2(off.ok, qPrintable(off.message));
            QVERIFY(notesOf(off).isEmpty());
        }
        QCOMPARE(safe.noteRequests, 2);
        QCOMPARE(gel.noteRequests, 0);
        QVERIFY(!stored(tb, offItem).has_value());
    }
};

QTEST_MAIN(TstNotes)
#include "tst_notes.moc"
