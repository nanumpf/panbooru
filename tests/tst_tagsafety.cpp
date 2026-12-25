// Safe mode: tag suggestions leave out mostly explicit tags, judged by each tag's General post
// count (docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md).

#include "backend/library/itemservice.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/booruregistry.h"
#include "backend/source/sourceservice.h"
#include "backend/source/tagsafety.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"
#include "svccall.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSemaphore>
#include <QSqlQuery>
#include <QUrlQuery>
#include <QtTest>
#include <algorithm>
#include <limits>
#include <memory>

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

QUrlQuery queryOf(const FakeRequest &r)
{
    return QUrlQuery(QString::fromLatin1(r.target.mid(r.target.indexOf('?') + 1)));
}

QString param(const FakeRequest &r, const QString &key)
{
    return queryOf(r).queryItemValue(key, QUrl::FullyDecoded);
}

FakeResponse countResponse(qint64 n)
{
    return FakeResponse::json(
        200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"limit", 1}, {"offset", 0}, {"count", n}}},
                                       {"post", QJsonArray()}})
                 .toJson(QJsonDocument::Compact));
}

/// The tag a General-count check asks about, or empty for any other request.
QString checkedTag(const FakeRequest &r)
{
    if (param(r, "s") != "post")
        return {};
    const QString tags = param(r, "tags");
    const QString suffix = QStringLiteral(" rating:general");
    return tags.endsWith(suffix) ? tags.chopped(suffix.size()) : QString();
}

QStringList names(const QJsonArray &suggestions)
{
    QStringList out;
    for (const QJsonValue &s : suggestions)
        out << s.toObject().value("name").toString();
    return out;
}

/// A count reply that also carries one post with `tags`, as a `limit=1` check gets it.
FakeResponse countResponseWithPost(qint64 n, const QString &tags)
{
    const QJsonObject post{{"id", 1}, {"tags", tags}, {"rating", "general"}, {"width", 1}, {"height", 1},
                           {"file_url", "https://img3.gelbooru.com/images/aa/bb/x.jpg"}};
    return FakeResponse::json(
        200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"limit", 1}, {"offset", 0}, {"count", n}}},
                                       {"post", QJsonArray{post}}})
                 .toJson(QJsonDocument::Compact));
}

/// Gelbooru with the autocomplete fixture (hat 1737201, hatsune_miku 156281, hat_only 942783)
/// and General counts from `general`; a name missing there answers 500. A name in `firstPost`
/// also answers with one post carrying those tags.
struct FakeGelbooru {
    QHash<QString, qint64> general;
    QHash<QString, QString> firstPost;
    QSet<QString> hang;
    QByteArray autocomplete = fixture("autocomplete.json");
    FakeHttpServer server{[this](const FakeRequest &r) {
        if (param(r, "s") == "tag")
            return FakeResponse::json(200, autocomplete);
        const QString tag = checkedTag(r);
        if (hang.contains(tag)) {
            FakeResponse h;
            h.hang = true;
            return h;
        }
        if (general.contains(tag) && firstPost.contains(tag))
            return countResponseWithPost(general.value(tag), firstPost.value(tag));
        if (general.contains(tag))
            return countResponse(general.value(tag));
        return FakeResponse::json(500, "{}");
    }};
    int checks(const QString &tag = {}) const
    {
        int n = 0;
        for (const FakeRequest &r : server.requests())
            if (!checkedTag(r).isEmpty() && (tag.isEmpty() || checkedTag(r) == tag))
                ++n;
        return n;
    }
};

qint64 storedRows(Backend &b, const QString &name, const QString &source = "gelbooru")
{
    qint64 n = -1;
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare("select count(*) from tag_safety where source = ? and name = ?");
        q.addBindValue(source);
        q.addBindValue(name);
        if (q.exec() && q.next())
            n = q.value(0).toLongLong();
    });
    return n;
}

/// Gelbooru's tag list for the warm-up: page `pid` holds 100 tags `t<pid>_<i>` (General count
/// half the total); General-count checks answer from the same rule. `failFirstPage` answers the
/// first tag-list request with 429.
struct FakeTagList {
    bool failFirstPage = false;
    int pages = 0;
    FakeHttpServer server{[this](const FakeRequest &r) {
        if (param(r, "s") == "tag") {
            if (failFirstPage && pages++ == 0)
                return FakeResponse::json(429, "{}");
            const int pid = param(r, "pid").toInt();
            QJsonArray tags;
            for (int i = 0; i < 100; ++i)
                tags.append(QJsonObject{{"id", pid * 100 + i},
                                        {"name", QStringLiteral("t%1_%2").arg(pid).arg(i)},
                                        {"count", 10000 - pid * 100 - i},
                                        {"type", 0}});
            return FakeResponse::json(
                200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", 100}}}, {"tag", tags}})
                         .toJson(QJsonDocument::Compact));
        }
        return countResponse(1000);
    }};
    int requests(const QString &key, const QString &value) const
    {
        int n = 0;
        for (const FakeRequest &r : server.requests())
            if (param(r, key) == value)
                ++n;
        return n;
    }
    /// Tag-list requests for page `pid`.
    int pageRequests(int pid) const
    {
        int n = 0;
        for (const FakeRequest &r : server.requests())
            if (param(r, "s") == "tag" && param(r, "pid") == QString::number(pid))
                ++n;
        return n;
    }
};

qint64 scalar(Backend &b, const QString &sql)
{
    qint64 n = -1;
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (q.exec(sql) && q.next())
            n = q.value(0).toLongLong();
    });
    return n;
}
} // namespace

class TstTagSafety : public QObject
{
    Q_OBJECT

    static void setUp(TestBackend &tb, FakeGelbooru &g, bool safe = true)
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(g.server.baseUrl()));
        const auto r = svc::saveSettings(svc::be(tb), QJsonObject{{"userId", "u1"}, {"apiKey", "k1"}});
        QVERIFY2(r.ok, qPrintable(r.message));
        tb.backend->setSafeMode(safe);
    }

    static QJsonArray suggest(TestBackend &tb)
    {
        const auto r = svc::autocomplete(svc::be(tb), QJsonObject{{"pattern", "hat"}});
        if (!r.ok)
            qWarning("autocomplete failed: %s", qPrintable(r.message));
        return r.data.toObject().value("suggestions").toArray();
    }

    /// Warm-up with test timing (no delay, 10 ms ticks, 2 pages) against `list`.
    static TagSafety &warmUp(TestBackend &tb, FakeTagList &list, bool credentials = true)
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(list.server.baseUrl()));
        if (credentials)
            svc::saveSettings(svc::be(tb), QJsonObject{{"userId", "u1"}, {"apiKey", "k1"}});
        TagSafety &ts = tb.svc<SourceService>()->tagSafety();
        ts.setWarmupTimingForTesting(0, 10, 2);
        return ts;
    }

private slots:
    void hidesMostlyExplicit()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.general = {{"hat", 500000}, {"hatsune_miku", 100000}, {"hat_only", 1000}};
        setUp(tb, g);
        const QJsonArray s = suggest(tb);
        QCOMPARE(names(s), QStringList({"hat", "hatsune_miku"}));
        QCOMPARE(s.at(0).toObject().value("count").toInteger(), 500000);
        QCOMPARE(s.at(1).toObject().value("count").toInteger(), 100000);
        QCOMPARE(s.at(1).toObject().value("category").toString(), QString("character"));
    }

    // Gelbooru searches an aliased tag as its target (yuri_sex finds yuri's posts), so the
    // General count would be the target's. A check whose post lacks the tag hides the tag.
    void aliasedTagHidden()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.general = {{"hat", 500000}, {"hatsune_miku", 100000}, {"hat_only", 900000}};
        g.firstPost = {{"hat", "1girl hat solo"}, {"hat_only", "1girl hat solo"}};
        setUp(tb, g);
        const QJsonArray s = suggest(tb);
        QCOMPARE(names(s), QStringList({"hat", "hatsune_miku"}));
        QCOMPARE(storedRows(*tb.backend, "hat_only"), 1);
        QCOMPARE(scalar(*tb.backend, "select general_count from tag_safety where name = 'hat_only'"), 0);
    }

    void notSafeSendsNoChecks()
    {
        TestBackend tb;
        FakeGelbooru g;
        setUp(tb, g, false);
        const QJsonArray s = suggest(tb);
        QCOMPARE(names(s), QStringList({"hat", "hatsune_miku", "hat_only"}));
        QCOMPARE(s.at(0).toObject().value("count").toInteger(), 1737201);
        QCOMPARE(g.server.requests().size(), 1);
    }

    void failedCheckHides()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.general = {{"hat", 500000}, {"hatsune_miku", 100000}}; // hat_only answers 500
        setUp(tb, g);
        QCOMPARE(names(suggest(tb)), QStringList({"hat", "hatsune_miku"}));
        QCOMPARE(storedRows(*tb.backend, "hat_only"), 0);
        QCOMPARE(storedRows(*tb.backend, "hat"), 1);
    }

    void slowCheckHidesWithinTimeout()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.general = {{"hatsune_miku", 100000}, {"hat_only", 942783}};
        g.hang = {"hat"};
        setUp(tb, g);
        tb.svc<SourceService>()->tagSafety().setCheckTimeoutForTesting(200);
        QElapsedTimer t;
        t.start();
        QCOMPARE(names(suggest(tb)), QStringList({"hatsune_miku", "hat_only"}));
        QVERIFY(t.elapsed() < 5000);
    }

    void storedCheckReused()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.general = {{"hat", 500000}, {"hatsune_miku", 100000}, {"hat_only", 1000}};
        setUp(tb, g);
        suggest(tb);
        const int before = int(g.server.requests().size());
        QCOMPARE(names(suggest(tb)), QStringList({"hat", "hatsune_miku"}));
        QCOMPARE(int(g.server.requests().size()), before + 1); // only the suggestions
    }

    void bigTotalChangeRechecks()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.general = {{"hat", 500000}, {"hatsune_miku", 100000}, {"hat_only", 1000}};
        setUp(tb, g);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert into tag_safety values ('gelbooru', ?, ?, ?, ?)");
            for (const auto &[name, general, total] :
                 {std::tuple{"hat", 500000, 1000000}, std::tuple{"hatsune_miku", 90000, 156281}}) {
                q.addBindValue(QString::fromLatin1(name));
                q.addBindValue(general);
                q.addBindValue(total);
                q.addBindValue(now);
                QVERIFY(q.exec());
            }
        });
        const QJsonArray s = suggest(tb);
        QCOMPARE(g.checks("hat"), 1);          // stored at 1000000, now 1737201: +73%
        QCOMPARE(g.checks("hatsune_miku"), 0); // stored total unchanged
        QCOMPARE(s.at(1).toObject().value("count").toInteger(), 90000);
    }

    void syntaxTagHiddenWithoutRequest()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.autocomplete = R"({"@attributes":{"limit":10,"offset":0,"count":2},"tag":[
            {"id":1,"name":"-_-","count":5000,"type":0,"ambiguous":0},
            {"id":2,"name":"hat","count":1737201,"type":0,"ambiguous":0}]})";
        g.general = {{"-_-", 5000}, {"hat", 500000}};
        setUp(tb, g);
        QCOMPARE(names(suggest(tb)), QStringList({"hat"}));
        QCOMPARE(g.checks("-_-"), 0);
    }

    void sameTagCheckedOnce()
    {
        TestBackend tb;
        FakeGelbooru g;
        g.general = {{"hat", 500000}, {"hatsune_miku", 100000}, {"hat_only", 1000}};
        setUp(tb, g);
        auto *source = tb.svc<SourceService>();
        int replies = 0;
        QStringList first, second;
        QMetaObject::invokeMethod(source, [&] {
            source->autocomplete("hat", [&](const Result &r) {
                first = names(r.data.toObject().value("suggestions").toArray());
                ++replies;
            });
            source->autocomplete("hat", [&](const Result &r) {
                second = names(r.data.toObject().value("suggestions").toArray());
                ++replies;
            });
        });
        QTRY_COMPARE(replies, 2);
        QCOMPARE(first, QStringList({"hat", "hatsune_miku"}));
        QCOMPARE(second, first);
        QCOMPARE(g.checks("hat"), 1);
        QCOMPARE(g.checks("hatsune_miku"), 1);
        QCOMPARE(g.checks("hat_only"), 1);
    }

    void warmupChecksTopTags()
    {
        TestBackend tb;
        FakeTagList list;
        TagSafety &ts = warmUp(tb, list);
        QTRY_VERIFY_WITH_TIMEOUT(ts.warmupDone(), 20000);
        QCOMPARE(scalar(*tb.backend, "select count(*) from tag_safety"), 200);
        QCOMPARE(scalar(*tb.backend, "select done from tag_safety_warmup where source = 'gelbooru'"), 1);
        QCOMPARE(list.pageRequests(2), 0);
    }

    // The warm-up shows in the task bar: JobService::list carries its progress while it runs, a
    // "tagCheck" change announces it, and it leaves the list once done.
    void warmupShowsAsTask()
    {
        TestBackend tb;
        FakeTagList list;
        int announced = 0;
        connect(tb.backend.get(), &Backend::changed, this, [&](const QString &kind) {
            if (kind == QLatin1String("tagCheck"))
                ++announced;
        });
        QCOMPARE(svc::jobs(*tb.backend).data.toObject().value("tagCheck").type(), QJsonValue::Null);
        TagSafety &ts = warmUp(tb, list);
        QTRY_VERIFY_WITH_TIMEOUT(ts.warmupProgress().has_value(), 5000);
        QVERIFY(announced > 0);
        const QJsonObject running = svc::jobs(*tb.backend).data.toObject().value("tagCheck").toObject();
        QCOMPARE(running.value("total").toInt(), 200);
        QVERIFY(running.value("checked").toInt() <= 200);
        QTRY_VERIFY_WITH_TIMEOUT(ts.warmupDone(), 20000);
        QVERIFY(!ts.warmupProgress().has_value());
        QCOMPARE(svc::jobs(*tb.backend).data.toObject().value("tagCheck").type(), QJsonValue::Null);
    }

    void warmupResumes()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into tag_safety_warmup (source, next_page) values ('gelbooru', 1)"));
        });
        FakeTagList list;
        TagSafety &ts = warmUp(tb, list);
        QTRY_VERIFY_WITH_TIMEOUT(ts.warmupDone(), 20000);
        QCOMPARE(list.pageRequests(0), 0);
        QCOMPARE(scalar(*tb.backend, "select count(*) from tag_safety"), 100);
    }

    // The warm-up runs while the app is running, whatever the workspace's safe mode is: it keeps
    // going when an unsafe workspace is open.
    void warmupRunsWhenNotSafe()
    {
        TestBackend tb;
        FakeTagList list;
        TagSafety &ts = warmUp(tb, list);
        tb.backend->setSafeMode(true);
        QTRY_VERIFY(list.requests("s", "post") > 0);
        tb.backend->setSafeMode(false);
        QTRY_VERIFY_WITH_TIMEOUT(ts.warmupDone(), 20000);
        QCOMPARE(scalar(*tb.backend, "select count(*) from tag_safety"), 200);
    }

    void warmupNeedsCredentials()
    {
        TestBackend tb;
        FakeTagList list;
        warmUp(tb, list, false);
        QTest::qWait(200);
        QCOMPARE(list.server.requests().size(), 0);
    }

    // G35: while the keychain is still being read (an unanswered prompt at startup), neither the
    // warm-up, which looks for the keys every second, nor opening Favorites waits for it.
    void pendingKeychainDoesNotBlockTheCaller_data()
    {
        QTest::addColumn<bool>("warmup");
        QTest::newRow("warm-up progress") << true;
        QTest::newRow("Favorites page") << false;
    }
    void pendingKeychainDoesNotBlockTheCaller()
    {
        QFETCH(bool, warmup);
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        auto prompt = std::make_shared<QSemaphore>(0);
        const auto answered = qScopeGuard([prompt] { prompt->release(); });
        auto store = makeCachedSecretStore(
            [path, prompt]() -> std::unique_ptr<SecretStore> {
                prompt->acquire(); // the user has not answered the keychain prompt yet
                return std::make_unique<FileSecretStore>(path);
            },
            {gelbooru_keys::userId, gelbooru_keys::apiKey, gelbooru_keys::validated});
        Backend backend(DataPaths{dir.path() + "/data", dir.path() + "/cache"}, std::move(store));
        QVERIFY(backend.open());
        waitForBoorus(backend);
        TagSafety &ts = backend.service<SourceService>()->tagSafety();
        ts.setWarmupTimingForTesting(0, 10, 2);
        // Its first tick reads the stored progress; the reader answers in order, so afterwards the
        // warm-up looks for the keys.
        QTest::qWait(50);
        bool read = false;
        backend.db().read([](QSqlDatabase &) {}, this, [&read] { read = true; });
        QTRY_VERIFY(read);

        // The shortest of several calls: a busy machine can only make single ones longer.
        qint64 shortest = std::numeric_limits<qint64>::max();
        for (int i = 0; i < 5; ++i) {
            QElapsedTimer t;
            t.start();
            if (warmup)
                ts.warmupProgress();
            else
                backend.service<library::ItemService>()->favoritesPage(
                    {}, {}, 0, library::SearchBlacklist::Mode::Show, [](const Result &) {});
            shortest = std::min(shortest, t.elapsed());
        }
        QVERIFY2(shortest < 100, qPrintable(QStringLiteral("every call blocked the caller for at "
                                                           "least %1 ms")
                                                .arg(shortest)));
    }

    // Gelbooru switched off (another booru is the default): the walk waits and leaves the task
    // bar, then goes on where it was once Gelbooru is on again.
    void warmupPausesWhileGelbooruIsOff()
    {
        TestBackend tb;
        panbooru::core::BooruProfile other;
        for (const auto &p : panbooru::core::knownBoorus())
            if (p.id == "safebooru.org")
                other = p;
        QVERIFY(runOn(*tb.backend, &BooruRegistry::add, other, QByteArray()).ok);
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setDefault, QString("safebooru.org")).ok);
        FakeTagList list;
        TagSafety &ts = warmUp(tb, list);
        QTRY_VERIFY(list.requests("s", "post") > 0);
        QVERIFY(ts.warmupProgress().has_value());

        int announced = 0;
        connect(&ts, &TagSafety::warmupProgressChanged, this, [&] { ++announced; });
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("gelbooru"), false).ok);
        QVERIFY(!ts.warmupProgress().has_value());
        QTRY_VERIFY(announced > 0);
        QTest::qWait(1500); // long enough to run through the queued tags if it didn't wait
        QVERIFY(!ts.warmupDone());

        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("gelbooru"), true).ok);
        QTRY_VERIFY_WITH_TIMEOUT(ts.warmupDone(), 20000);
        // The check that was out when Gelbooru went off may have been refused.
        QVERIFY(scalar(*tb.backend, "select count(*) from tag_safety") >= 199);
    }

    void warmupPausesWhenRateLimited()
    {
        TestBackend tb;
        FakeTagList list;
        list.failFirstPage = true;
        warmUp(tb, list);
        QTRY_COMPARE(list.server.requests().size(), 1);
        QTest::qWait(300); // the fetcher's backoff starts at 2 s
        QCOMPARE(list.server.requests().size(), 1);
    }

    void checksCappedInFlight()
    {
        TestBackend tb;
        FakeGelbooru g;
        QJsonArray tags;
        for (int i = 0; i < 10; ++i) {
            const QString name = QStringLiteral("hat_%1").arg(i);
            tags.append(QJsonObject{{"id", i}, {"name", name}, {"count", 1000}, {"type", 0}});
            g.hang.insert(name);
        }
        g.autocomplete = QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", 10}}}, {"tag", tags}})
                             .toJson(QJsonDocument::Compact);
        setUp(tb, g);
        tb.svc<SourceService>()->tagSafety().setCheckTimeoutForTesting(200);
        QCOMPARE(names(suggest(tb)), QStringList());
        QTest::qWait(300);
        QCOMPARE(g.checks(), 4);
    }

    void warmupYieldsToUserRequests()
    {
        TestBackend tb;
        FakeTagList list;
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(list.server.baseUrl()));
        svc::saveSettings(svc::be(tb), QJsonObject{{"userId", "u1"}, {"apiKey", "k1"}});
        TagSafety &ts = tb.svc<SourceService>()->tagSafety();
        QVERIFY(tb.run(&SourceService::count, QString("cat"), QStringList()).ok); // a user request
        ts.setWarmupTimingForTesting(0, 10, 2); // the warm-up starts only after it
        QTest::qWait(1000);
        QCOMPARE(list.pageRequests(0), 0);
        QTRY_VERIFY_WITH_TIMEOUT(list.pageRequests(0) > 0, 5000);
    }

    // A safe workspace searches Gelbooru only: another booru's suggestions aren't asked for, and
    // it never runs the warm-up.
    void otherBoorusAreNotAskedWhenSafe()
    {
        TestBackend tb;
        panbooru::core::BooruProfile profile;
        for (const auto &p : panbooru::core::knownBoorus())
            if (p.id == "safebooru.org")
                profile = p;
        const QHash<QString, qint64> general{{"landscape", 4000}, {"landscape_background", 1}};
        FakeHttpServer server([&](const FakeRequest &r) {
            if (r.target.startsWith("/autocomplete.php")) {
                QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() +
                        "/fixtures/boorus/rule34.xxx/autocomplete.json");
                if (!f.open(QIODevice::ReadOnly))
                    qFatal("missing fixture");
                return FakeResponse::json(200, f.readAll());
            }
            FakeResponse x;
            x.headers = {{"Content-Type", "text/xml"}};
            x.body = "<posts count=\"" + QByteArray::number(general.value(checkedTag(r))) +
                     "\" offset=\"0\"></posts>";
            return x;
        });
        QVERIFY(runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray()).ok);
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(server.baseUrl()));
        tb.backend->setSafeMode(true);
        const auto r = tb.run(&SourceService::autocompleteOn, QString("safebooru.org"), QString("land"));
        QCOMPARE(r.code, QString("BOORU_UNAVAILABLE"));
        QCOMPARE(server.requests().size(), 0);
        QCOMPARE(storedRows(*tb.backend, "landscape", "safebooru.org"), 0);

        GelbooruClient client(*tb.backend, profile);
        TagSafety ts(*tb.backend, client);
        ts.setWarmupTimingForTesting(0, 10, 2);
        const qsizetype before = server.requests().size();
        ts.setWarmupEnabled(true);
        QTest::qWait(200);
        QCOMPARE(server.requests().size(), before);
        QCOMPARE(scalar(*tb.backend, "select count(*) from tag_safety_warmup"), 0);
    }
};

QTEST_GUILESS_MAIN(TstTagSafety)
#include "tst_tagsafety.moc"
