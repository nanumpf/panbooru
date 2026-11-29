#include "backend/log.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/gelbooruclient.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>
#include <atomic>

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

QStringList g_log;
void captureHandler(QtMsgType, const QMessageLogContext &, const QString &msg)
{
    g_log << msg; // deliberately NOT redacted: the code itself must never emit secrets
}

const QString kKey = QStringLiteral("KEYSECRET9f8e7d6c5b4a");
const QString kUser = QStringLiteral("uid424242");

/// In-memory store whose reads can be made to fail (a denied or cancelled keychain prompt) and
/// whose writes of one key can be made to fail.
struct FlakySecretStore : SecretStore {
    QHash<QString, QString> *values;
    bool *unreadable;
    QString failWrite;
    FlakySecretStore(QHash<QString, QString> *v, bool *u) : values(v), unreadable(u) {}
    bool set(const QString &k, const QString &v) override
    {
        if (k == failWrite)
            return false;
        values->insert(k, v);
        return true;
    }
    QString get(const QString &k) const override { return *unreadable ? QString() : values->value(k); }
    bool remove(const QString &k) override
    {
        values->remove(k);
        return true;
    }
    bool readable(const QString &) const override { return !*unreadable; }
};

struct FlakyBackend {
    QTemporaryDir dir;
    QHash<QString, QString> values;
    bool unreadable = false;
    FlakySecretStore *store = nullptr;
    std::unique_ptr<Backend> backend;
    FlakyBackend()
    {
        auto s = std::make_unique<FlakySecretStore>(&values, &unreadable);
        store = s.get();
        backend = std::make_unique<Backend>(DataPaths{dir.path() + "/data", dir.path() + "/cache"},
                                            std::move(s));
        QString err;
        if (!backend->open(&err))
            qFatal("backend open failed: %s", qPrintable(err));
    }
    Result call(const QString &m, const QString &p, const QJsonValue &b = QJsonValue::Undefined)
    {
        return backend->router().call(m, p, b);
    }
};

/// Inner store for the cache test: reads fail until `allow` is set.
struct PromptStore : SecretStore {
    std::shared_ptr<std::atomic<bool>> allow;
    explicit PromptStore(std::shared_ptr<std::atomic<bool>> a) : allow(std::move(a)) {}
    bool set(const QString &, const QString &) override { return true; }
    QString get(const QString &k) const override { return read(k).value_or(QString()); }
    std::optional<QString> read(const QString &k) const override
    {
        if (!allow->load())
            return std::nullopt;
        return k == "a" ? QStringLiteral("va") : QString();
    }
    bool remove(const QString &) override { return true; }
};
} // namespace

class TstSource : public QObject
{
    Q_OBJECT

    static GelbooruFetcher *attach(TestBackend &tb, FakeHttpServer &server)
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        return f;
    }
    static void saveCreds(TestBackend &tb)
    {
        const auto r = tb.call("POST", "/api/settings/gelbooru",
                               QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QVERIFY2(r.ok, qPrintable(r.message));
    }

private slots:
    void searchShapeAndWire()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        attach(tb, server);
        saveCreds(tb);
        const auto r = tb.call("POST", "/api/source/gelbooru/search",
                               QJsonObject{{"query", "video"}, {"page", 2},
                                           {"ratings", QJsonArray{"general", "sensitive"}}});
        QVERIFY2(r.ok, qPrintable(r.message));
        const QJsonObject data = r.data.toObject();
        QCOMPARE(data.value("total").toInteger(), 14684182);
        const QJsonArray posts = data.value("posts").toArray();
        QCOMPARE(posts.size(), 2);
        const QJsonObject p = posts.at(0).toObject();
        QCOMPARE(p.value("id").toString(), QString("15358368"));
        QCOMPARE(p.value("kind").toString(), QString("video"));
        QCOMPARE(p.value("mediaType").toString(), QString("video/mp4"));
        QCOMPARE(p.value("rating").toString(), QString("general"));
        QCOMPARE(p.value("score").toInt(), 1);
        QCOMPARE(p.value("width").toInt(), 854);
        QCOMPARE(p.value("postedAt").toDouble(), 1795860066000.0); // 04:01:06 -0600
        QVERIFY(p.value("tags").toArray().contains("video"));
        QVERIFY(p.value("mediaRef").toString().startsWith("r:"));
        QVERIFY(p.value("previewRef").toString().startsWith("r:"));
        // The video's sample equals its file, so there is no distinct sample.
        QVERIFY(!p.contains("sampleRef"));
        const QJsonObject second = posts.at(1).toObject();
        QVERIFY(second.value("sampleRef").toString().startsWith("r:"));
        QCOMPARE(second.value("kind").toString(), QString("image"));
        QVERIFY(second.value("tags").toArray().contains("c++"));
        // QML never sees upstream URLs.
        QVERIFY(!QJsonDocument(data).toJson().contains("gelbooru.com"));

        QCOMPARE(server.requests().size(), 1);
        const FakeRequest &req = server.requests().first();
        const QUrlQuery q = queryOf(req);
        QCOMPARE(q.queryItemValue("page"), QString("dapi"));
        QCOMPARE(q.queryItemValue("json"), QString("1"));
        QCOMPARE(q.queryItemValue("s"), QString("post"));
        QCOMPARE(q.queryItemValue("q"), QString("index"));
        QCOMPARE(q.queryItemValue("limit"), QString("20"));
        QCOMPARE(q.queryItemValue("pid"), QString("2"));
        QCOMPARE(QUrl::fromPercentEncoding(q.queryItemValue("tags").toUtf8()),
                 QString("video -rating:explicit -rating:questionable"));
        QCOMPARE(q.queryItemValue("user_id"), kUser);
        QCOMPARE(q.queryItemValue("api_key"), kKey);
        QVERIFY(!req.has("origin"));
        QVERIFY(!req.has("cookie"));
    }

    void searchBadBodyUsesDefaults()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        attach(tb, server);
        const auto r = tb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"page", "x"}});
        QVERIFY(r.ok);
        const QUrlQuery q = queryOf(server.requests().first());
        QCOMPARE(q.queryItemValue("pid"), QString("0"));
        QCOMPARE(q.queryItemValue("tags"), QString());
        // No credentials configured: none are sent.
        QVERIFY(!q.hasQueryItem("api_key"));
        QVERIFY(!q.hasQueryItem("user_id"));
    }

    void searchEmptyAndUpstreamErrors()
    {
        TestBackend tb;
        int mode = 0;
        FakeHttpServer server([&](const FakeRequest &) {
            switch (mode) {
            case 0:
                return FakeResponse::json(200, fixture("empty.json"));
            case 1: {
                FakeResponse r;
                r.status = 200;
                r.add("Content-Type", "text/html");
                r.body = "<html>nope</html>";
                return r;
            }
            default:
                return FakeResponse::json(401, "{}");
            }
        });
        attach(tb, server);
        auto r = tb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"query", "zzz"}});
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("posts").toArray().size(), 0);
        QVERIFY(!r.data.toObject().contains("total"));
        mode = 1;
        r = tb.call("POST", "/api/source/gelbooru/search", QJsonObject{});
        QCOMPARE(r.status, 502);
        QCOMPARE(r.code, QString("UPSTREAM_INVALID"));
        mode = 2;
        r = tb.call("POST", "/api/source/gelbooru/search", QJsonObject{});
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
    }

    void savedPostsUseItemRef()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        attach(tb, server);
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                      "snapshot_id, source, remote_id, retention_state) values "
                      "('item-1','h',1,0,'snap','gelbooru','15355736','kept')");
            QVERIFY(q.exec());
        });
        const auto r = tb.call("POST", "/api/source/gelbooru/search", QJsonObject{});
        const QJsonArray posts = r.data.toObject().value("posts").toArray();
        QVERIFY(posts.at(0).toObject().value("mediaRef").toString().startsWith("r:"));
        QCOMPARE(posts.at(1).toObject().value("mediaRef").toString(), QString("i:item-1"));
    }

    void postById()
    {
        TestBackend tb;
        bool empty = false;
        FakeHttpServer server([&](const FakeRequest &) {
            return FakeResponse::json(200, empty ? fixture("empty.json") : fixture("post-single.json"));
        });
        attach(tb, server);
        auto r = tb.call("GET", "/api/source/gelbooru/posts/15358368");
        QVERIFY2(r.ok, qPrintable(r.message));
        const QJsonObject post = r.data.toObject().value("post").toObject();
        QCOMPARE(post.value("id").toString(), QString("15358368"));
        QCOMPARE(post.value("kind").toString(), QString("video"));
        QCOMPARE(queryOf(server.requests().first()).queryItemValue("id"), QString("15358368"));
        empty = true;
        r = tb.call("GET", "/api/source/gelbooru/posts/1");
        QCOMPARE(r.status, 404);
        const int before = server.requests().size();
        r = tb.call("GET", "/api/source/gelbooru/posts/abc");
        QCOMPARE(r.status, 400);
        QCOMPARE(server.requests().size(), before);
    }

    void tagsAreCached()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("tags.json"));
        });
        attach(tb, server);
        const QJsonObject body{{"names", QJsonArray{"1girl", "video", "1girl"}}};
        auto r = tb.call("POST", "/api/source/gelbooru/tags", body);
        QVERIFY2(r.ok, qPrintable(r.message));
        QJsonArray tags = r.data.toObject().value("tags").toArray();
        QCOMPARE(tags.size(), 2);
        QCOMPARE(tags.at(0).toObject().value("category").toString(), QString("general"));
        QCOMPARE(tags.at(1).toObject().value("category").toString(), QString("metadata"));
        QCOMPARE(tags.at(1).toObject().value("count").toInteger(), 109172);
        QCOMPARE(QUrl::fromPercentEncoding(queryOf(server.requests().first()).queryItemValue("names").toUtf8()),
                 QString("1girl video"));

        r = tb.call("POST", "/api/source/gelbooru/tags", body);
        QVERIFY(r.ok);
        QCOMPARE(server.requests().size(), 1); // served from source_tags

        // Stale rows refresh; when upstream is down the stale rows are still served.
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery(db).exec("update source_tags set fetched_at = 1");
        });
        server.close();
        r = tb.call("POST", "/api/source/gelbooru/tags", body);
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("tags").toArray().size(), 2);

        // Unknown tags with a dead upstream are an error, not an empty success.
        r = tb.call("POST", "/api/source/gelbooru/tags", QJsonObject{{"names", QJsonArray{"nope"}}});
        QVERIFY(!r.ok);
        QCOMPARE(r.status, 502);

        r = tb.call("POST", "/api/source/gelbooru/tags", QJsonObject{{"names", QJsonArray{}}});
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("tags").toArray().size(), 0);
    }

    void autocomplete()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("autocomplete.json"));
        });
        attach(tb, server);
        const auto r = tb.call("POST", "/api/source/gelbooru/autocomplete",
                               QJsonObject{{"pattern", "ha_t%"}});
        QVERIFY(r.ok);
        const QJsonArray s = r.data.toObject().value("suggestions").toArray();
        QCOMPARE(s.size(), 3);
        QCOMPARE(s.at(1).toObject().value("category").toString(), QString("character"));
        QCOMPARE(s.at(2).toObject().value("category").toString(), QString("unknown"));
        const QUrlQuery q = queryOf(server.requests().first());
        QCOMPARE(QUrl::fromPercentEncoding(q.queryItemValue("name_pattern").toUtf8()),
                 QString("ha\\_t\\%%"));
        QCOMPARE(q.queryItemValue("orderby"), QString("count"));
        QCOMPARE(q.queryItemValue("limit"), QString("10"));
        QCOMPARE(q.queryItemValue("s"), QString("tag"));
    }

    void dateBounds()
    {
        // Synthetic universe: id n was created at base + n * 40 s, ids 1..60000.
        const qint64 base = QDateTime(QDate(2026, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const qint64 maxId = 60000;
        auto createdAt = [&](qint64 id) {
            const QDateTime t = QDateTime::fromMSecsSinceEpoch(base + id * 40000, QTimeZone::UTC);
            return QLocale::c().toString(t, "ddd MMM d HH:mm:ss") + " +0000 " + QString::number(t.date().year());
        };
        auto post = [&](qint64 id) {
            return QJsonObject{{"id", id}, {"created_at", createdAt(id)}, {"tags", "x"}};
        };
        int calls = 0;
        FakeHttpServer server([&](const FakeRequest &req) {
            ++calls;
            const QUrlQuery q = queryOf(req);
            const QString tags = QUrl::fromPercentEncoding(q.queryItemValue("tags").toUtf8());
            const int limit = q.queryItemValue("limit").toInt();
            QJsonArray out;
            if (tags == "sort:id:desc") {
                out.append(post(maxId));
            } else {
                const qint64 min = tags.split(' ').first().mid(5).toLongLong();
                for (qint64 id = min; id < min + limit && id <= maxId; ++id)
                    out.append(post(id));
            }
            return FakeResponse::json(
                200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", maxId}}},
                                               {"post", out}}).toJson());
        });
        TestBackend tb;
        attach(tb, server);

        auto expectedId = [&](const QString &day, bool after) {
            const QDate d = QDate::fromString(day, Qt::ISODate).addDays(after ? 1 : 0);
            const qint64 instant = QDateTime(d, QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
            return qint64(std::ceil(double(instant - base) / 40000.0));
        };
        const auto r = tb.call("POST", "/api/source/gelbooru/date-bounds",
                               QJsonObject{{"from", "2026-01-10"}, {"to", "2026-01-12"}, {"timeZone", "UTC"}});
        QVERIFY2(r.ok, qPrintable(r.code + r.message));
        QCOMPARE(r.data.toObject().value("fromId").toInteger(), expectedId("2026-01-10", false));
        QCOMPARE(r.data.toObject().value("toId").toInteger(), expectedId("2026-01-12", true));
        QVERIFY(calls > 2 && calls < 80); // bracket search, not a scan

        // Probes were remembered in posted_id_samples.
        int samples = 0;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select count(*) from posted_id_samples");
            q.next();
            samples = q.value(0).toInt();
        });
        QVERIFY(samples >= calls - 1);

        // Repeated bound costs no request.
        const int before = calls;
        const auto again = tb.call("POST", "/api/source/gelbooru/date-bounds",
                                   QJsonObject{{"from", "2026-01-10"}, {"timeZone", "UTC"}});
        QCOMPARE(calls, before);
        QCOMPARE(again.data.toObject().value("fromId").toInteger(), expectedId("2026-01-10", false));

        // A bound after the newest post: fromId = newest + 1, no toId.
        const auto future = tb.call("POST", "/api/source/gelbooru/date-bounds",
                                    QJsonObject{{"from", "2030-01-01"}, {"to", "2030-02-01"}, {"timeZone", "UTC"}});
        QVERIFY(future.ok);
        QCOMPARE(future.data.toObject().value("fromId").toInteger(), maxId + 1);
        QVERIFY(!future.data.toObject().contains("toId"));

        // Invalid / inverted ranges are rejected locally.
        QCOMPARE(tb.call("POST", "/api/source/gelbooru/date-bounds",
                         QJsonObject{{"from", "2026-02-01"}, {"to", "2026-01-01"}}).status, 400);
        QCOMPARE(tb.call("POST", "/api/source/gelbooru/date-bounds",
                         QJsonObject{{"from", "nope"}}).status, 400);
    }

    void rateLimitIsVisibleAndNotRetried()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.status = 429;
            r.add("Retry-After", "20");
            return r;
        });
        attach(tb, server);
        auto r = tb.call("POST", "/api/source/gelbooru/search", QJsonObject{});
        QCOMPARE(r.status, 429);
        QCOMPARE(r.code, QString("RATE_LIMITED"));
        QVERIFY(r.retryable);
        QVERIFY(r.extra.value("retryAfterMs").toDouble() > 15000);
        r = tb.call("POST", "/api/source/gelbooru/autocomplete", QJsonObject{{"pattern", "a"}});
        QCOMPARE(r.status, 429);
        QCOMPARE(server.requests().size(), 1);
        const auto st = tb.call("GET", "/api/source/gelbooru/status");
        QVERIFY(st.data.toObject().value("limited").toBool());
        QCOMPARE(st.data.toObject().value("consecutiveFailures").toInt(), 1);
    }

    void settingsNeverLeakSecrets()
    {
        TestBackend tb;
        QJsonObject empty = tb.call("GET", "/api/settings/gelbooru").data.toObject();
        QCOMPARE(empty.value("configured").toBool(), false);
        QCOMPARE(empty.value("validated").toBool(), false);
        QVERIFY(!empty.contains("userId"));

        QCOMPARE(tb.call("POST", "/api/settings/gelbooru", QJsonObject{{"userId", "x"}}).status, 400);
        QCOMPARE(tb.call("POST", "/api/settings/gelbooru",
                         QJsonObject{{"userId", "u"}, {"apiKey", QString(300, 'k')}}).status, 400);

        const auto saved = tb.call("POST", "/api/settings/gelbooru",
                                   QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QVERIFY(saved.ok);
        const auto got = tb.call("GET", "/api/settings/gelbooru");
        // Same shape as docs/api/settings/gelbooru.json.
        QCOMPARE(got.data.toObject().keys(), QStringList({"configured", "userId", "validated"}));
        QCOMPARE(got.data.toObject().value("configured").toBool(), true);
        QCOMPARE(got.data.toObject().value("validated").toBool(), false);
        for (const auto &res : {saved, got}) {
            const QByteArray all = QJsonDocument(res.data.toObject()).toJson() + res.message.toUtf8();
            QVERIFY(!all.contains(kKey.toUtf8()));
        }

        QVERIFY(tb.call("DELETE", "/api/settings/gelbooru").ok);
        QCOMPARE(tb.call("GET", "/api/settings/gelbooru").data.toObject().value("configured").toBool(), false);
    }

    void validateProbesAndStoresFlag()
    {
        TestBackend tb;
        bool good = true;
        FakeHttpServer server([&](const FakeRequest &req) {
            const QUrlQuery q = queryOf(req);
            if (good && q.queryItemValue("api_key") == kKey)
                return FakeResponse::json(200, fixture("posts.json"));
            return FakeResponse::json(401, "{}");
        });
        attach(tb, server);

        // Wrong key: rejected, nothing saved.
        good = false;
        auto r = tb.call("POST", "/api/settings/gelbooru/validate",
                         QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QCOMPARE(r.status, 502);
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(tb.call("GET", "/api/settings/gelbooru").data.toObject().value("configured").toBool(), false);

        // Nothing saved and nothing in the body: nothing to probe.
        QCOMPARE(tb.call("POST", "/api/settings/gelbooru/validate", QJsonObject{}).status, 400);

        good = true;
        r = tb.call("POST", "/api/settings/gelbooru/validate",
                    QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("validated").toBool(), true);
        QCOMPARE(r.data.toObject().value("configured").toBool(), true);
        const FakeRequest &req = server.requests().last();
        QCOMPARE(queryOf(req).queryItemValue("limit"), QString("1"));
        QCOMPARE(queryOf(req).queryItemValue("user_id"), kUser);
        QVERIFY(!QJsonDocument(r.data.toObject()).toJson().contains(kKey.toUtf8()));

        // Re-validate stored credentials; failure flips the flag.
        QVERIFY(tb.call("POST", "/api/settings/gelbooru/validate", QJsonObject{}).ok);
        good = false;
        QCOMPARE(tb.call("POST", "/api/settings/gelbooru/validate", QJsonObject{}).status, 502);
        QCOMPARE(tb.call("GET", "/api/settings/gelbooru").data.toObject().value("validated").toBool(), false);
    }

    void credentialsNeverReachLogs()
    {
        g_log.clear();
        QLoggingCategory::setFilterRules("panbooru.api.debug=true\n*.debug=true");
        const auto previous = qInstallMessageHandler(captureHandler);
        {
            TestBackend tb;
            int mode = 0;
            FakeHttpServer server([&](const FakeRequest &) {
                switch (mode) {
                case 0:
                    return FakeResponse::json(200, fixture("posts.json"));
                case 1:
                    return FakeResponse::json(401, "{}");
                case 2: {
                    FakeResponse r;
                    r.status = 429;
                    return r;
                }
                default: {
                    FakeResponse r;
                    r.hang = false;
                    r.status = 302;
                    r.add("Location", "http://127.0.0.1:1/?api_key=" + kKey.toUtf8());
                    return r;
                }
                }
            });
            auto *f = attach(tb, server);
            f->setBackoff(1, 1);
            saveCreds(tb);
            for (mode = 0; mode < 4; ++mode) {
                QTest::qWait(10);
                tb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"query", "a"}});
                tb.call("POST", "/api/source/gelbooru/tags", QJsonObject{{"names", QJsonArray{"a"}}});
                tb.call("POST", "/api/source/gelbooru/autocomplete", QJsonObject{{"pattern", "a"}});
                tb.call("GET", "/api/source/gelbooru/posts/5");
                tb.call("POST", "/api/source/gelbooru/date-bounds",
                        QJsonObject{{"from", "2026-01-01"}, {"timeZone", "UTC"}});
                tb.call("POST", "/api/settings/gelbooru/validate",
                        QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
                tb.call("POST", "/api/settings/gelbooru/validate", QJsonObject{});
            }
            tb.call("GET", "/api/settings/gelbooru");
        }
        qInstallMessageHandler(previous);
        QLoggingCategory::setFilterRules(QString());
        QVERIFY2(!g_log.isEmpty(), "expected the request log to be exercised");
        for (const QString &line : g_log) {
            QVERIFY2(!line.contains(kKey), qPrintable("api key in log: " + line));
            QVERIFY2(!line.contains(kUser), qPrintable("user id in log: " + line));
        }
        // And the shared redactor strips them from anything else that slips through.
        QVERIFY(!redact("GET /index.php?api_key=" + kKey + "&user_id=" + kUser).contains(kKey));
        QVERIFY(!redact("GET /index.php?api_key=" + kKey + "&user_id=" + kUser).contains(kUser));
    }

    void failedValidationKeepsWorkingCredentials()
    {
        TestBackend tb;
        const QString otherKey = QStringLiteral("OTHERKEY1234");
        FakeHttpServer server([&](const FakeRequest &req) {
            const QUrlQuery q = queryOf(req);
            if (q.queryItemValue("api_key") == kKey && q.queryItemValue("user_id") == kUser)
                return FakeResponse::json(200, fixture("posts.json"));
            return FakeResponse::json(401, "{}");
        });
        attach(tb, server);
        QVERIFY(tb.call("POST", "/api/settings/gelbooru/validate",
                        QJsonObject{{"userId", kUser}, {"apiKey", kKey}}).ok);

        // Partial entries and rejected pairs never touch the stored pair.
        QCOMPARE(tb.call("POST", "/api/settings/gelbooru/validate", QJsonObject{{"userId", "77"}}).status, 400);
        QCOMPARE(tb.call("POST", "/api/settings/gelbooru/validate", QJsonObject{{"apiKey", otherKey}}).status, 400);
        QCOMPARE(tb.call("POST", "/api/settings/gelbooru/validate",
                         QJsonObject{{"userId", "77"}, {"apiKey", otherKey}}).status, 502);
        QCOMPARE(tb.backend->secrets().get(gelbooru_keys::userId), kUser);
        QCOMPARE(tb.backend->secrets().get(gelbooru_keys::apiKey), kKey);

        // ...and searches keep authenticating with it.
        QVERIFY(tb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"query", "a"}}).ok);
        QCOMPARE(queryOf(server.requests().last()).queryItemValue("api_key"), kKey);
    }

    void partialStoredCredentialsSendNothing()
    {
        TestBackend tb;
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        attach(tb, server);
        QVERIFY(tb.backend->secrets().set(gelbooru_keys::userId, kUser));
        const auto r = tb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"query", "a"}});
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(server.requests().size(), 0);

        // Nothing configured at all: anonymous requests are still allowed.
        QVERIFY(tb.backend->secrets().remove(gelbooru_keys::userId));
        QVERIFY(tb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"query", "a"}}).ok);
        QCOMPARE(queryOf(server.requests().last()).queryItemValue("api_key"), QString());
    }

    void unreadableKeychainSendsNothing()
    {
        FlakyBackend fb;
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        auto *f = qobject_cast<GelbooruFetcher *>(fb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        fb.values.insert(gelbooru_keys::userId, kUser);
        fb.values.insert(gelbooru_keys::apiKey, kKey);
        fb.unreadable = true; // e.g. Escape at the macOS keychain access prompt

        const auto r = fb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"query", "a"}});
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(server.requests().size(), 0);
        const QJsonObject st = fb.call("GET", "/api/settings/gelbooru").data.toObject();
        QCOMPARE(st.value("unavailable").toBool(), true);
        QCOMPARE(fb.call("POST", "/api/settings/gelbooru/validate", QJsonObject{}).status, 503);
        QCOMPARE(fb.values.value(gelbooru_keys::apiKey), kKey); // untouched

        fb.unreadable = false;
        QVERIFY(fb.call("POST", "/api/source/gelbooru/search", QJsonObject{{"query", "a"}}).ok);
        QCOMPARE(queryOf(server.requests().last()).queryItemValue("user_id"), kUser);
    }

    void failedSecondWriteRestoresFirst()
    {
        FlakyBackend fb;
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        auto *f = qobject_cast<GelbooruFetcher *>(fb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        fb.values.insert(gelbooru_keys::userId, kUser);
        fb.values.insert(gelbooru_keys::apiKey, kKey);
        fb.store->failWrite = gelbooru_keys::apiKey;
        const auto r = fb.call("POST", "/api/settings/gelbooru/validate",
                               QJsonObject{{"userId", "77"}, {"apiKey", "OTHERKEY1234"}});
        QCOMPARE(r.code, QString("SECRET_UNAVAILABLE"));
        QCOMPARE(fb.values.value(gelbooru_keys::userId), kUser);
        QCOMPARE(fb.values.value(gelbooru_keys::apiKey), kKey);
    }

    void cachedStoreTreatsFailedReadAsUnknown()
    {
        auto allow = std::make_shared<std::atomic<bool>>(false);
        auto store = makeCachedSecretStore(std::make_unique<PromptStore>(allow), {"a", "b"});
        QCOMPARE(store->get("a"), QString());
        QTRY_VERIFY(!store->readable("a")); // denied, not "not set"
        QVERIFY(!store->readable("b"));
        allow->store(true);
        store->retryUnreadable();
        QTRY_VERIFY(store->readable("a"));
        QCOMPARE(store->get("a"), QString("va"));
        QVERIFY(store->readable("b"));
        QCOMPARE(store->get("b"), QString());
    }

    void redactedUrlHelper()
    {
        const QUrl url = GelbooruClient::buildUrl({{"tags", "a b+c"}, {"user_id", kUser}, {"api_key", kKey}});
        const QString shown = GelbooruClient::redactedUrl(url);
        QVERIFY(!shown.contains(kKey));
        QVERIFY(!shown.contains(kUser));
        QVERIFY(url.toEncoded().contains("tags=a%20b%2Bc"));
    }
};

QTEST_MAIN(TstSource)
#include "tst_source.moc"
