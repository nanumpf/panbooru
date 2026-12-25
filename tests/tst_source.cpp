#include "backend/log.h"
#include "svccall.h"
#include "backend/library/itemstore.h"
#include "backend/library/removal.h"
#include "backend/library/safesql.h"
#include "backend/media/mediaref.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/net/destinationpolicy.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/tagmatcher.h"
#include "backendtestutil.h"
#include "core/blacklist.h"
#include "core/booruprofile.h"
#include "core/booruquery.h"
#include "libraryutil.h"
#include "fakehttpserver.h"
#include "heldsecretstore.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSqlQuery>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThread>
#include <QUrlQuery>
#include <QtTest>
#include <atomic>
#include <optional>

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

QByteArray booruFixture(const QString &path)
{
    QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/fixtures/boorus/" + path);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", qPrintable(path));
    return f.readAll();
}

panbooru::core::BooruProfile knownBooru(const QString &id)
{
    for (const auto &p : panbooru::core::knownBoorus())
        if (p.id == id)
            return p;
    qFatal("unknown booru %s", qPrintable(id));
}

FakeResponse xmlResponse(const QByteArray &body)
{
    FakeResponse r;
    r.status = 200;
    r.add("Content-Type", "text/xml");
    r.body = body;
    return r;
}

/// One post of a Gelbooru-engine XML reply on `host`, its file named after `md5`.
QByteArray xmlPost(const QString &host, qint64 id, const QString &rating, const QString &tags,
                   const QString &md5)
{
    return QStringLiteral("<post id=\"%1\" rating=\"%2\" tags=\"%3\" md5=\"%4\" "
                          "file_url=\"https://%5/images/1/%4.jpg\" "
                          "preview_url=\"https://%5/thumbnails/1/thumbnail_%4.jpg\" "
                          "width=\"10\" height=\"10\" created_at=\"Thu Dec 17 20:26:08 +0100 2026\"/>")
        .arg(id)
        .arg(rating, tags, md5, host)
        .toUtf8();
}

QByteArray xmlPosts(qint64 count, const QList<QByteArray> &posts)
{
    QByteArray out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><posts count=\"" +
                     QByteArray::number(count) + "\" offset=\"0\">";
    for (const QByteArray &p : posts)
        out += p;
    return out + "</posts>";
}

QByteArray xmlTags(const QList<std::tuple<QString, int, qint64>> &tags)
{
    QByteArray out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><tags type=\"array\">";
    for (const auto &[name, type, count] : tags)
        out += QStringLiteral("<tag type=\"%1\" count=\"%2\" name=\"%3\" ambiguous=\"false\" id=\"1\"/>")
                   .arg(type)
                   .arg(count)
                   .arg(name)
                   .toUtf8();
    return out + "</tags>";
}

/// Sends one request through `client` and waits for its result.
UpstreamResult awaitUpstream(const std::function<void(std::function<void(UpstreamResult)>)> &send)
{
    std::optional<UpstreamResult> out;
    send([&](UpstreamResult r) { out = std::move(r); });
    QDeadlineTimer deadline(10000);
    while (!out && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
    if (!out)
        qFatal("upstream request timed out");
    return *out;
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

/// A Backend over the real cache whose keychain answers each read after 300 ms; reads of other
/// boorus' keys fail when `failBooruReads` is set (a denied prompt).
std::unique_ptr<Backend> slowKeychainBackend(QTemporaryDir &dir, bool failBooruReads)
{
    struct SlowStore : FileSecretStore {
        bool fail;
        SlowStore(const QString &path, bool f) : FileSecretStore(path), fail(f) {}
        std::optional<QString> read(const QString &k) const override
        {
            QThread::msleep(300);
            if (fail && k.startsWith(QLatin1String("booru.")))
                return std::nullopt;
            return FileSecretStore::get(k);
        }
        QString get(const QString &k) const override { return read(k).value_or(QString()); }
    };
    const QString path = dir.path() + "/s.json";
    auto store = makeCachedSecretStore(
        [path, failBooruReads]() -> std::unique_ptr<SecretStore> {
            return std::make_unique<SlowStore>(path, failBooruReads);
        },
        {gelbooru_keys::userId, gelbooru_keys::apiKey, gelbooru_keys::validated});
    auto backend = std::make_unique<Backend>(
        DataPaths{dir.path() + "/data", dir.path() + "/cache"}, std::move(store));
    QString err;
    if (!backend->open(&err))
        qFatal("backend open failed: %s", qPrintable(err));
    waitForBoorus(*backend);
    return backend;
}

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
        const auto r = svc::saveSettings(svc::be(tb), QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QVERIFY2(r.ok, qPrintable(r.message));
    }
    /// Adds the known booru `id` through the registry and points its API host at `server`.
    static void addBooru(TestBackend &tb, FakeHttpServer &server, const QString &id)
    {
        const auto profile = knownBooru(id);
        const Result r = runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray());
        QVERIFY2(r.ok, qPrintable(r.message));
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride(profile.apiHost, QUrl(server.baseUrl()));
    }
    static Result searchOn(TestBackend &tb, const QString &booru, const QString &query,
                           const QStringList &ratings = {},
                           const std::optional<panbooru::core::BlacklistList> &blacklist =
                               panbooru::core::BlacklistList())
    {
        return tb.run(&SourceService::searchOn, booru, query, ratings, qint64(0), blacklist);
    }
    static QStringList postIds(const Result &r)
    {
        QStringList out;
        for (const QJsonValue &p : r.data.toObject().value("posts").toArray())
            out << p.toObject().value("id").toString();
        return out;
    }
    static QString tagsSent(const FakeRequest &r)
    {
        return queryOf(r).queryItemValue("tags", QUrl::FullyDecoded);
    }

    /// A booru with the tags `tags`; it answers a search with the page `posts` has for its tags.
    struct MatchSite {
        QHash<QString, qint64> tags; ///< name -> post count
        QHash<QString, QByteArray> posts; ///< tags sent -> reply, an empty page without one
        int tagStatus = 200, postStatus = 200;
        bool holdTags = false;
        FakeHttpServer server{[this](const FakeRequest &r) { return answer(r); }};

        FakeResponse answer(const FakeRequest &r) const
        {
            const QUrlQuery q = queryOf(r);
            if (r.target.startsWith("/autocomplete.php"))
                return FakeResponse::json(200, "[]");
            FakeResponse out;
            if (q.queryItemValue("s") == "tag") {
                const QString name = q.queryItemValue("name", QUrl::FullyDecoded);
                out = xmlResponse(tags.contains(name) ? xmlTags({{name, 0, tags.value(name)}})
                                                      : xmlTags({}));
                out.status = tagStatus;
                out.hold = holdTags;
            } else {
                out = xmlResponse(posts.value(tagsSent(r), xmlPosts(0, {})));
                out.status = postStatus;
            }
            return out;
        }
        static QByteArray page(int id, const QString &tags)
        {
            return xmlPosts(1, {xmlPost("safebooru.org", id, "g", tags,
                                        QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0')))});
        }
        QStringList searches() const { return asked("post", "tags"); }
        QStringList lookups() const { return asked("tag", "name"); }
        QStringList asked(const QString &kind, const QString &value) const
        {
            QStringList out;
            for (const FakeRequest &r : server.requests())
                if (queryOf(r).queryItemValue("s") == kind)
                    out << queryOf(r).queryItemValue(value, QUrl::FullyDecoded);
            return out;
        }
    };
    /// Stores `match` for `name` ("": missing) on `booru`.
    static void know(TestBackend &tb, const QString &name, const QString &match,
                     const QString &booru = "safebooru.org")
    {
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert or replace into tag_matches (source, name, match, how, checked_at) "
                      "values (?, ?, ?, ?, ?)");
            q.addBindValue(booru);
            q.addBindValue(name);
            q.addBindValue(match.isEmpty() ? QVariant(QMetaType::fromType<QString>())
                                           : QVariant(match));
            q.addBindValue(match.isEmpty() ? "missing" : "folded");
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            QVERIFY(q.exec());
        });
    }
    /// Makes the stored match of `name` old enough to be looked up anew.
    static void age(TestBackend &tb, const QString &name)
    {
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("update tag_matches set checked_at = checked_at - ? where name = ?");
            q.addBindValue(TagMatcher::kMatchTtlMs + 1000);
            q.addBindValue(name);
            QVERIFY(q.exec());
            QCOMPARE(q.numRowsAffected(), 1);
        });
    }
    static int stored(TestBackend &tb)
    {
        int rows = -1;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (q.exec("select count(*) from tag_matches") && q.next())
                rows = q.value(0).toInt();
        });
        return rows;
    }
    static Result searchMatched(TestBackend &tb, const QString &query,
                                const panbooru::core::BlacklistList &blacklist = {},
                                qint64 page = 0, const QJsonObject &matched = {},
                                const QString &booru = "safebooru.org")
    {
        return awaitReply([&](Reply reply) {
            tb.svc<SourceService>()->searchMatchedOn(booru, query, {}, page, blacklist,
                                                     std::move(reply), matched);
        });
    }
    static QJsonObject tagsUsed(const Result &r)
    {
        return r.data.toObject().value("tagsUsed").toObject();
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
        const auto r = svc::search(svc::be(tb), QJsonObject{{"query", "video"}, {"page", 2},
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
        const auto r = svc::search(svc::be(tb), QJsonObject{{"page", "x"}});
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
        auto r = svc::search(svc::be(tb), QJsonObject{{"query", "zzz"}});
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("posts").toArray().size(), 0);
        QCOMPARE(r.data.toObject().value("total").toInteger(-1), 0);
        mode = 1;
        r = svc::search(svc::be(tb), QJsonObject{});
        QCOMPARE(r.code, QString("UPSTREAM_INVALID"));
        mode = 2;
        r = svc::search(svc::be(tb), QJsonObject{});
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
        const auto r = svc::search(svc::be(tb), QJsonObject{});
        const QJsonArray posts = r.data.toObject().value("posts").toArray();
        QVERIFY(posts.at(0).toObject().value("mediaRef").toString().startsWith("r:"));
        QCOMPARE(posts.at(1).toObject().value("mediaRef").toString(), QString("i:item-1"));
    }

    // A video's poster comes only from the upstream preview: saving from a search must record it,
    // and an item saved without one gets this page's preview (and keeps it from then on).
    void savedVideosKeepTheirPreview()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        attach(tb, server);
        const auto snapshotOf = [&](const QString &itemId) {
            QJsonObject out;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare("select ps.snapshot from saved_items si join post_snapshots ps on "
                          "ps.id = si.snapshot_id where si.id = ?");
                q.addBindValue(itemId);
                if (q.exec() && q.next())
                    out = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
            });
            return out;
        };
        const QString thumb =
            "https://img3.gelbooru.com/thumbnails/0a/1b/thumbnail_0a1b2c3d4e5f60718293a4b5c6d7e8f9.jpg";

        // Saving the post as QML holds it (refs only) stores the preview URL.
        auto r = svc::search(svc::be(tb), QJsonObject{});
        QVERIFY(r.ok);
        const QJsonObject video = r.data.toObject().value("posts").toArray().at(0).toObject();
        const auto fav =
            svc::addFavorite(svc::be(tb), panbooru::app::library::favoriteBody(video.toVariantMap()));
        QVERIFY2(fav.ok, qPrintable(fav.message));
        const QString itemId = fav.data.toObject().value("itemId").toString();
        QCOMPARE(snapshotOf(itemId).value("previewUrl").toString(), thumb);

        // An item saved before that: the search hands out the remote preview and repairs it.
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("update post_snapshots set snapshot = json_remove(snapshot, '$.previewUrl') "
                      "where item_id = ?");
            q.addBindValue(itemId);
            QVERIFY(q.exec());
        });
        QVERIFY(!snapshotOf(itemId).contains("previewUrl"));
        r = svc::search(svc::be(tb), QJsonObject{});
        const QJsonObject again = r.data.toObject().value("posts").toArray().at(0).toObject();
        QCOMPARE(again.value("mediaRef").toString(), "i:" + itemId);
        QVERIFY(again.value("previewRef").toString().startsWith("r:"));
        QTRY_COMPARE(snapshotOf(itemId).value("previewUrl").toString(), thumb);

        // Repaired: the next search uses the item again.
        r = svc::search(svc::be(tb), QJsonObject{});
        const QJsonObject repaired = r.data.toObject().value("posts").toArray().at(0).toObject();
        QCOMPARE(repaired.value("previewRef").toString(), "i:" + itemId);
    }

    void postById()
    {
        TestBackend tb;
        bool empty = false;
        FakeHttpServer server([&](const FakeRequest &) {
            return FakeResponse::json(200, empty ? fixture("empty.json") : fixture("post-single.json"));
        });
        attach(tb, server);
        auto r = svc::post(svc::be(tb), "15358368");
        QVERIFY2(r.ok, qPrintable(r.message));
        const QJsonObject post = r.data.toObject().value("post").toObject();
        QCOMPARE(post.value("id").toString(), QString("15358368"));
        QCOMPARE(post.value("kind").toString(), QString("video"));
        QCOMPARE(queryOf(server.requests().first()).queryItemValue("id"), QString("15358368"));
        empty = true;
        r = svc::post(svc::be(tb), "1");
        QCOMPARE(r.code, QString("NOT_FOUND"));
        const int before = server.requests().size();
        r = svc::post(svc::be(tb), "abc");
        QCOMPARE(r.code, QString("BAD_REQUEST"));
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
        auto r = svc::tags(svc::be(tb), body);
        QVERIFY2(r.ok, qPrintable(r.message));
        QJsonArray tags = r.data.toObject().value("tags").toArray();
        QCOMPARE(tags.size(), 2);
        QCOMPARE(tags.at(0).toObject().value("category").toString(), QString("general"));
        QCOMPARE(tags.at(1).toObject().value("category").toString(), QString("metadata"));
        QCOMPARE(tags.at(1).toObject().value("count").toInteger(), 109172);
        QCOMPARE(QUrl::fromPercentEncoding(queryOf(server.requests().first()).queryItemValue("names").toUtf8()),
                 QString("1girl video"));

        r = svc::tags(svc::be(tb), body);
        QVERIFY(r.ok);
        QCOMPARE(server.requests().size(), 1); // served from source_tags

        // Stale rows refresh; when upstream is down the stale rows are still served.
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery(db).exec("update source_tags set fetched_at = 1");
        });
        server.close();
        r = svc::tags(svc::be(tb), body);
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("tags").toArray().size(), 2);

        // Unknown tags with a dead upstream are an error, not an empty success.
        r = svc::tags(svc::be(tb), QJsonObject{{"names", QJsonArray{"nope"}}});
        QVERIFY(!r.ok);
        QCOMPARE(r.code, QString("UPSTREAM_UNAVAILABLE"));

        r = svc::tags(svc::be(tb), QJsonObject{{"names", QJsonArray{}}});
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
        const auto r = svc::autocomplete(svc::be(tb), QJsonObject{{"pattern", "ha_t%"}});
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
        const auto r = svc::dateBounds(svc::be(tb), QJsonObject{{"from", "2026-01-10"}, {"to", "2026-01-12"}, {"timeZone", "UTC"}});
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
        const auto again = svc::dateBounds(svc::be(tb), QJsonObject{{"from", "2026-01-10"}, {"timeZone", "UTC"}});
        QCOMPARE(calls, before);
        QCOMPARE(again.data.toObject().value("fromId").toInteger(), expectedId("2026-01-10", false));

        // A bound after the newest post: fromId = newest + 1, no toId.
        const auto future = svc::dateBounds(svc::be(tb), QJsonObject{{"from", "2030-01-01"}, {"to", "2030-02-01"}, {"timeZone", "UTC"}});
        QVERIFY(future.ok);
        QCOMPARE(future.data.toObject().value("fromId").toInteger(), maxId + 1);
        QVERIFY(!future.data.toObject().contains("toId"));

        // Invalid / inverted ranges are rejected locally.
        QCOMPARE(svc::dateBounds(svc::be(tb), QJsonObject{{"from", "2026-02-01"}, {"to", "2026-01-01"}}).code, QString("BAD_REQUEST"));
        QCOMPARE(svc::dateBounds(svc::be(tb), QJsonObject{{"from", "nope"}}).code, QString("BAD_REQUEST"));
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
        auto r = svc::search(svc::be(tb), QJsonObject{});
        QCOMPARE(r.code, QString("RATE_LIMITED"));
        QVERIFY(r.retryable);
        QVERIFY(r.extra.value("retryAfterMs").toDouble() > 15000);
        r = svc::autocomplete(svc::be(tb), QJsonObject{{"pattern", "a"}});
        QCOMPARE(r.code, QString("RATE_LIMITED"));
        QCOMPARE(server.requests().size(), 1);
        const auto st = svc::sourceStatus(svc::be(tb));
        QVERIFY(st.data.toObject().value("limited").toBool());
        QCOMPARE(st.data.toObject().value("consecutiveFailures").toInt(), 1);
    }

    void settingsNeverLeakSecrets()
    {
        TestBackend tb;
        QJsonObject empty = svc::settings(svc::be(tb)).data.toObject();
        QCOMPARE(empty.value("configured").toBool(), false);
        QCOMPARE(empty.value("validated").toBool(), false);
        QVERIFY(!empty.contains("userId"));

        QCOMPARE(svc::saveSettings(svc::be(tb), QJsonObject{{"userId", "x"}}).code, QString("BAD_REQUEST"));
        QCOMPARE(svc::saveSettings(svc::be(tb), QJsonObject{{"userId", "u"}, {"apiKey", QString(300, 'k')}}).code, QString("BAD_REQUEST"));

        const auto saved = svc::saveSettings(svc::be(tb), QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QVERIFY(saved.ok);
        const auto got = svc::settings(svc::be(tb));
        QCOMPARE(got.data.toObject().keys(), QStringList({"configured", "userId", "validated"}));
        QCOMPARE(got.data.toObject().value("configured").toBool(), true);
        QCOMPARE(got.data.toObject().value("validated").toBool(), false);
        for (const auto &res : {saved, got}) {
            const QByteArray all = QJsonDocument(res.data.toObject()).toJson() + res.message.toUtf8();
            QVERIFY(!all.contains(kKey.toUtf8()));
        }

        QVERIFY(svc::clearSettings(svc::be(tb)).ok);
        QCOMPARE(svc::settings(svc::be(tb)).data.toObject().value("configured").toBool(), false);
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
        auto r = svc::validateSettings(svc::be(tb), QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(svc::settings(svc::be(tb)).data.toObject().value("configured").toBool(), false);

        // Nothing saved and nothing in the body: nothing to probe.
        QCOMPARE(svc::validateSettings(svc::be(tb), QJsonObject{}).code, QString("BAD_REQUEST"));

        good = true;
        r = svc::validateSettings(svc::be(tb), QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("validated").toBool(), true);
        QCOMPARE(r.data.toObject().value("configured").toBool(), true);
        const FakeRequest &req = server.requests().last();
        QCOMPARE(queryOf(req).queryItemValue("limit"), QString("1"));
        QCOMPARE(queryOf(req).queryItemValue("user_id"), kUser);
        QVERIFY(!QJsonDocument(r.data.toObject()).toJson().contains(kKey.toUtf8()));

        // Re-validate stored credentials; failure flips the flag.
        QVERIFY(svc::validateSettings(svc::be(tb), QJsonObject{}).ok);
        good = false;
        QCOMPARE(svc::validateSettings(svc::be(tb), QJsonObject{}).code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(svc::settings(svc::be(tb)).data.toObject().value("validated").toBool(), false);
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
                svc::search(svc::be(tb), QJsonObject{{"query", "a"}});
                svc::tags(svc::be(tb), QJsonObject{{"names", QJsonArray{"a"}}});
                svc::autocomplete(svc::be(tb), QJsonObject{{"pattern", "a"}});
                svc::post(svc::be(tb), "5");
                svc::dateBounds(svc::be(tb), QJsonObject{{"from", "2026-01-01"}, {"timeZone", "UTC"}});
                svc::validateSettings(svc::be(tb), QJsonObject{{"userId", kUser}, {"apiKey", kKey}});
                svc::validateSettings(svc::be(tb), QJsonObject{});
            }
            svc::settings(svc::be(tb));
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
        QVERIFY(svc::validateSettings(svc::be(tb), QJsonObject{{"userId", kUser}, {"apiKey", kKey}}).ok);

        // Partial entries and rejected pairs never touch the stored pair.
        QCOMPARE(svc::validateSettings(svc::be(tb), QJsonObject{{"userId", "77"}}).code, QString("BAD_REQUEST"));
        QCOMPARE(svc::validateSettings(svc::be(tb), QJsonObject{{"apiKey", otherKey}}).code, QString("BAD_REQUEST"));
        QCOMPARE(svc::validateSettings(svc::be(tb), QJsonObject{{"userId", "77"}, {"apiKey", otherKey}}).code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(tb.backend->secrets().get(gelbooru_keys::userId), kUser);
        QCOMPARE(tb.backend->secrets().get(gelbooru_keys::apiKey), kKey);

        // ...and searches keep authenticating with it.
        QVERIFY(svc::search(svc::be(tb), QJsonObject{{"query", "a"}}).ok);
        QCOMPARE(queryOf(server.requests().last()).queryItemValue("api_key"), kKey);
    }

    void partialStoredCredentialsSendNothing()
    {
        TestBackend tb;
        FakeHttpServer server([&](const FakeRequest &) { return FakeResponse::json(200, fixture("posts.json")); });
        attach(tb, server);
        QVERIFY(tb.backend->secrets().set(gelbooru_keys::userId, kUser));
        const auto r = svc::search(svc::be(tb), QJsonObject{{"query", "a"}});
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(server.requests().size(), 0);

        // Nothing configured at all: anonymous requests are still allowed.
        QVERIFY(tb.backend->secrets().remove(gelbooru_keys::userId));
        QVERIFY(svc::search(svc::be(tb), QJsonObject{{"query", "a"}}).ok);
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

        const auto r = svc::search(svc::be(fb), QJsonObject{{"query", "a"}});
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(server.requests().size(), 0);
        const QJsonObject st = svc::settings(svc::be(fb)).data.toObject();
        QCOMPARE(st.value("unavailable").toBool(), true);
        QCOMPARE(svc::validateSettings(svc::be(fb), QJsonObject{}).code, QString("SECRET_UNAVAILABLE"));
        QCOMPARE(fb.values.value(gelbooru_keys::apiKey), kKey); // untouched

        fb.unreadable = false;
        QVERIFY(svc::search(svc::be(fb), QJsonObject{{"query", "a"}}).ok);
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
        const auto r = svc::validateSettings(svc::be(fb), QJsonObject{{"userId", "77"}, {"apiKey", "OTHERKEY1234"}});
        QCOMPARE(r.code, QString("SECRET_UNAVAILABLE"));
        QCOMPARE(fb.values.value(gelbooru_keys::userId), kUser);
        QCOMPARE(fb.values.value(gelbooru_keys::apiKey), kKey);
    }

    // G20: a request made while new credentials are being written (the keychain may ask before
    // the second value) goes out with the old pair or the new one, never with half of each.
    void requestDuringASaveNeverMixesTwoAccounts()
    {
        struct Prompt {
            std::atomic<bool> on = false;
            QSemaphore shown, answered;
        };
        struct PromptingStore : FileSecretStore {
            using FileSecretStore::FileSecretStore;
            std::shared_ptr<Prompt> prompt;
            bool set(const QString &k, const QString &v) override
            {
                if (prompt->on && k == gelbooru_keys::apiKey) {
                    prompt->shown.release();
                    prompt->answered.acquire();
                }
                return FileSecretStore::set(k, v);
            }
        };
        QTemporaryDir dir;
        auto keychain = std::make_unique<PromptingStore>(dir.path() + "/s.json");
        const auto prompt = std::make_shared<Prompt>();
        keychain->prompt = prompt;
        QVERIFY(keychain->set(gelbooru_keys::userId, kUser));
        QVERIFY(keychain->set(gelbooru_keys::apiKey, kKey));
        Backend backend(DataPaths{dir.path() + "/data", dir.path() + "/cache"},
                        makeCachedSecretStore(std::unique_ptr<SecretStore>(std::move(keychain)),
                                              {gelbooru_keys::userId, gelbooru_keys::apiKey,
                                               gelbooru_keys::validated}));
        QString err;
        QVERIFY2(backend.open(&err), qPrintable(err));
        waitForBoorus(backend);
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        qobject_cast<GelbooruFetcher *>(backend.fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        QTRY_VERIFY(backend.secrets().readable(gelbooru_keys::apiKey));

        prompt->on = true;
        auto answer = qScopeGuard([prompt] { prompt->answered.release(); });
        auto *source = backend.service<SourceService>();
        std::optional<Result> saved;
        source->validateSettings("77", "OTHERKEY1234",
                                 Reply([&](const Result &r) { saved = r; }));
        QTRY_COMPARE(prompt->shown.available(), 1); // the user id is stored, the key is not yet
        std::optional<UpstreamResult> asked;
        source->client().request({{"s", "post"}, {"q", "index"}, {"tags", "during"}}, source,
                                 [&](UpstreamResult u) { asked = std::move(u); });
        answer.dismiss();
        prompt->answered.release();
        QTRY_VERIFY(saved);
        QVERIFY2(saved->ok, qPrintable(saved->message));
        QTRY_VERIFY(asked);
        for (const FakeRequest &r : server.requests()) {
            if (tagsSent(r) != "during")
                continue;
            const QString user = queryOf(r).queryItemValue("user_id");
            QCOMPARE(queryOf(r).queryItemValue("api_key"),
                     user == kUser ? kKey : QString("OTHERKEY1234"));
        }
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

    // Bug hunt F3: writes run on the cache's writer thread and report back on the caller's.
    void cachedStoreReportsWritesOnCallerThread()
    {
        struct RefusingStore : FileSecretStore {
            using FileSecretStore::FileSecretStore;
            bool set(const QString &k, const QString &v) override
            {
                return k != "refused" && FileSecretStore::set(k, v);
            }
        };
        QTemporaryDir dir;
        auto store = makeCachedSecretStore(std::make_unique<RefusingStore>(dir.path() + "/s.json"),
                                           {"a", "refused"});
        QObject context;
        std::optional<bool> stored;
        QThread *doneOn = nullptr;
        store->apply([](SecretStore &s) { return s.set("a", "1"); }, &context, [&](bool ok) {
            stored = ok;
            doneOn = QThread::currentThread();
        });
        QVERIFY(!stored); // never from within apply
        QTRY_VERIFY(stored.has_value());
        QVERIFY(*stored);
        QCOMPARE(doneOn, QThread::currentThread());
        QCOMPARE(store->get("a"), QString("1"));

        stored.reset();
        store->apply([](SecretStore &s) { return s.set("refused", "x"); }, &context,
                     [&](bool ok) { stored = ok; });
        QTRY_VERIFY(stored.has_value());
        QVERIFY(!*stored);
        QCOMPARE(store->get("refused"), QString()); // a failed write never reaches the cache
    }

    void redactedUrlHelper()
    {
        TestBackend tb;
        GelbooruClient client(*tb.backend);
        const QUrl url = client.buildUrl({{"tags", "a b+c"}, {"user_id", kUser}, {"api_key", kKey}});
        const QString shown = GelbooruClient::redactedUrl(url);
        QVERIFY(!shown.contains(kKey));
        QVERIFY(!shown.contains(kUser));
        QVERIFY(url.toEncoded().contains("tags=a%20b%2Bc"));
    }

    // Gelbooru requests stay byte for byte what they were before boorus came along.
    void gelbooruUrlIsUnchanged()
    {
        TestBackend tb;
        GelbooruClient implicit(*tb.backend);
        GelbooruClient explicitProfile(*tb.backend, panbooru::core::gelbooruProfile());
        const Params params{{"s", "post"}, {"q", "index"}, {"tags", "a b+c"}, {"limit", "20"}};
        const QByteArray expected =
            "https://gelbooru.com/index.php?page=dapi&json=1&s=post&q=index&tags=a%20b%2Bc&limit=20";
        QCOMPARE(implicit.buildUrl(params).toEncoded(), expected);
        QCOMPARE(explicitProfile.buildUrl(params).toEncoded(), expected);
        QCOMPARE(implicit.profile(), panbooru::core::gelbooruProfile());
    }

    void xmlBoorusGetXmlUrlsOnTheirApiHost()
    {
        TestBackend tb;
        GelbooruClient rule34(*tb.backend, knownBooru("rule34.xxx"));
        QCOMPARE(rule34.buildUrl({{"s", "post"}, {"q", "index"}, {"tags", "a b"}}).toEncoded(),
                 QByteArray("https://api.rule34.xxx/index.php?page=dapi&s=post&q=index&tags=a%20b"));
    }

    void xmlRepliesReachCallersAsJson()
    {
        TestBackend tb;
        tb.backend->fetcher()->setDestinations(
            {DestinationOptions::forProfile(panbooru::core::gelbooruProfile()),
             DestinationOptions::forProfile(knownBooru("safebooru.org"))});
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(server.baseUrl()));
        GelbooruClient client(*tb.backend, knownBooru("safebooru.org"));
        const UpstreamResult u = awaitUpstream([&](auto done) {
            client.request({{"s", "post"}, {"q", "index"}, {"limit", "3"}}, &client, done);
        });
        QVERIFY(u.ok);
        QCOMPARE(gelbooru::totalCount(u.json), std::optional<qint64>(3852884));
        QCOMPARE(gelbooru::normalizePosts(u.json, client.profile()).size(), 3);
        const FakeRequest &req = server.requests().first();
        QVERIFY(req.target.startsWith("/index.php?page=dapi&s=post&q=index&limit=3"));
        QVERIFY(!queryOf(req).hasQueryItem("json"));
        QVERIFY(!queryOf(req).hasQueryItem("user_id")); // no key stored, none needed
        QVERIFY(!queryOf(req).hasQueryItem("api_key"));
    }

    // Review focus 2: a missing or wrong key answered with HTTP 200 is rejected credentials.
    void missingKeyWith200IsAuth_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<bool>("withKey");
        QTest::addColumn<int>("reason");
        const QByteArray xml = booruFixture("rule34.xxx/error.xml");
        const QByteArray string =
            "\"Missing authentication. Go to api.rule34.xxx for more information\"";
        const int auth = int(UpstreamResult::Reason::Auth);
        const int invalid = int(UpstreamResult::Reason::Invalid);
        QTest::newRow("xml, no key") << xml << false << auth;
        QTest::newRow("xml, wrong key") << xml << true << auth;
        QTest::newRow("json string, no key") << string << false << auth;
        QTest::newRow("json string, wrong key") << string << true << auth;
        QTest::newRow("other error") << QByteArray("<error>Search is down</error>") << false << invalid;
        QTest::newRow("other string") << QByteArray("\"Search is down\"") << false << invalid;
        QTest::newRow("html") << QByteArray("<html><body>hi</body></html>") << false << invalid;
    }
    void missingKeyWith200IsAuth()
    {
        QFETCH(QByteArray, body);
        QFETCH(bool, withKey);
        QFETCH(int, reason);
        TestBackend tb;
        const auto r34 = knownBooru("rule34.xxx");
        tb.backend->fetcher()->setDestinations({DestinationOptions::forProfile(r34)});
        FakeHttpServer server([&](const FakeRequest &) { return xmlResponse(body); });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("api.rule34.xxx", QUrl(server.baseUrl()));
        if (withKey) {
            const BooruSecretKeys keys = secretKeys(r34.id);
            QVERIFY(tb.backend->secrets().set(keys.userId, "7"));
            QVERIFY(tb.backend->secrets().set(keys.apiKey, "WRONGKEY"));
        }
        GelbooruClient client(*tb.backend, r34);
        // `requestXml` (notes) hands any other XML to its caller, so only auth is checked there.
        const bool auth = reason == int(UpstreamResult::Reason::Auth);
        for (const bool xmlRequest : {false, true}) {
            if (xmlRequest && !auth)
                continue;
            const UpstreamResult u = awaitUpstream([&](auto done) {
                const Params params{{"s", "post"}, {"q", "index"}};
                if (xmlRequest)
                    client.requestXml(params, &client, done);
                else
                    client.request(params, &client, done);
            });
            QVERIFY(!u.ok);
            QCOMPARE(int(u.reason), reason);
        }
        QCOMPARE(queryOf(server.requests().first()).queryItemValue("api_key"),
                 withKey ? QString("WRONGKEY") : QString());
    }

    void credentialsStayWithTheirBooru()
    {
        TestBackend tb;
        const auto safe = knownBooru("safebooru.org");
        const auto r34 = knownBooru("rule34.xxx");
        tb.backend->fetcher()->setDestinations(
            {DestinationOptions::forProfile(panbooru::core::gelbooruProfile()),
             DestinationOptions::forProfile(safe), DestinationOptions::forProfile(r34)});
        FakeHttpServer server([](const FakeRequest &req) {
            if (req.target.startsWith("/autocomplete.php"))
                return FakeResponse::json(200, booruFixture("rule34.xxx/autocomplete.json"));
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        for (const char *host : {"gelbooru.com", "safebooru.org", "api.rule34.xxx"})
            f->setTestHostOverride(host, QUrl(server.baseUrl()));
        saveCreds(tb);
        const QString safeUser = QStringLiteral("uid313131");
        const QString safeKey = QStringLiteral("SAFEKEY0a1b2c3d");
        QVERIFY(tb.backend->secrets().set(secretKeys(safe.id).userId, safeUser));
        QVERIFY(tb.backend->secrets().set(secretKeys(safe.id).apiKey, safeKey));

        GelbooruClient safeClient(*tb.backend, safe);
        QVERIFY(awaitUpstream([&](auto done) {
            safeClient.request({{"s", "post"}, {"q", "index"}}, &safeClient, done);
        }).ok);
        const QByteArray safeTarget = server.requests().last().target;
        QVERIFY(safeTarget.contains(safeUser.toUtf8()));
        QVERIFY(safeTarget.contains(safeKey.toUtf8()));
        QVERIFY(!safeTarget.contains(kUser.toUtf8()));
        QVERIFY(!safeTarget.contains(kKey.toUtf8()));

        GelbooruClient gelbooruClient(*tb.backend);
        awaitUpstream([&](auto done) {
            gelbooruClient.request({{"s", "post"}, {"q", "index"}}, &gelbooruClient, done);
        });
        const QByteArray gelTarget = server.requests().last().target;
        QVERIFY(gelTarget.contains(kKey.toUtf8()));
        QVERIFY(!gelTarget.contains(safeUser.toUtf8()));
        QVERIFY(!gelTarget.contains(safeKey.toUtf8()));

        // rule34.xxx has no key of its own stored: it gets neither of the others.
        GelbooruClient r34Client(*tb.backend, r34);
        awaitUpstream([&](auto done) {
            r34Client.request({{"s", "post"}, {"q", "index"}}, &r34Client, done);
        });
        const QByteArray r34Target = server.requests().last().target;
        QVERIFY(!r34Target.contains("user_id"));
        QVERIFY(!r34Target.contains("api_key"));

        // The autocomplete never carries credentials, not even the booru's own.
        QVERIFY(tb.backend->secrets().set(secretKeys(r34.id).userId, safeUser));
        QVERIFY(tb.backend->secrets().set(secretKeys(r34.id).apiKey, safeKey));
        const UpstreamResult ac = awaitUpstream([&](auto done) {
            r34Client.requestAutocomplete("land scape&x", &r34Client, done);
        });
        QVERIFY(ac.ok);
        QCOMPARE(ac.json.toArray().size(), 3);
        const QByteArray acTarget = server.requests().last().target;
        QCOMPARE(acTarget, QByteArray("/autocomplete.php?q=land%20scape%26x"));
        for (const QString &secret : {kUser, kKey, safeUser, safeKey})
            QVERIFY(!acTarget.contains(secret.toUtf8()));
    }

    void autocompleteIsNotForGelbooru()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, booruFixture("rule34.xxx/autocomplete.json"));
        });
        attach(tb, server);
        GelbooruClient client(*tb.backend);
        const UpstreamResult u =
            awaitUpstream([&](auto done) { client.requestAutocomplete("land", &client, done); });
        QVERIFY(!u.ok);
        QCOMPARE(int(u.reason), int(UpstreamResult::Reason::Invalid));
        QCOMPARE(server.requests().size(), 0);
    }

    // A booru's keys are read on the cache's loader thread after its client is built: a request
    // sent before that waits for the load instead of failing, and only a failed load is a
    // credentials error.
    void requestWaitsForPendingKeyLoad_data()
    {
        QTest::addColumn<bool>("loadFails");
        QTest::newRow("loaded") << false;
        QTest::newRow("load failed") << true;
    }
    void requestWaitsForPendingKeyLoad()
    {
        QFETCH(bool, loadFails);
        QTemporaryDir dir;
        auto backend = slowKeychainBackend(dir, loadFails);
        const auto safe = knownBooru("safebooru.org");
        backend->fetcher()->setDestinations({DestinationOptions::forProfile(safe)});
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        qobject_cast<GelbooruFetcher *>(backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(server.baseUrl()));

        GelbooruClient client(*backend, safe);
        QVERIFY(!backend->secrets().readable(secretKeys(safe.id).apiKey)); // still loading
        QElapsedTimer t;
        t.start();
        const UpstreamResult u = awaitUpstream([&](auto done) {
            client.request({{"s", "post"}, {"q", "index"}}, &client, done);
            QVERIFY(t.elapsed() < 100); // the caller never waits on the keychain
        });
        if (loadFails) {
            QCOMPARE(int(u.reason), int(UpstreamResult::Reason::Credentials));
            QCOMPARE(server.requests().size(), 0);
        } else {
            QVERIFY(u.ok);
            QCOMPARE(server.requests().size(), 1);
            QVERIFY(!queryOf(server.requests().first()).hasQueryItem("api_key"));
        }
    }

    // A request waits for keys being read at most the client's cap (30 s by default), then
    // answers Credentials without sending; the keys arriving later change nothing.
    void keyWaitIsCapped()
    {
        QTemporaryDir dir;
        auto backend = slowKeychainBackend(dir, false);
        const auto safe = knownBooru("safebooru.org");
        backend->fetcher()->setDestinations({DestinationOptions::forProfile(safe)});
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        qobject_cast<GelbooruFetcher *>(backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(server.baseUrl()));

        GelbooruClient client(*backend, safe);
        QCOMPARE(client.keyWaitCap(), std::chrono::milliseconds(30000));
        client.setKeyWaitCap(std::chrono::milliseconds(20));
        int answers = 0;
        const UpstreamResult u = awaitUpstream([&](auto done) {
            client.request({{"s", "post"}, {"q", "index"}}, &client,
                           [&answers, done](UpstreamResult r) {
                               ++answers;
                               done(r);
                           });
        });
        QCOMPARE(int(u.reason), int(UpstreamResult::Reason::Credentials));
        QTRY_VERIFY(backend->secrets().readable(secretKeys(safe.id).apiKey));
        QTest::qWait(50);
        QCOMPARE(answers, 1);
        QCOMPARE(server.requests().size(), 0);
    }

    // At launch another booru's keys are read after the registry's load: a search on a booru
    // that needs them goes ahead and waits for them, it is not BOORU_UNAVAILABLE.
    void searchDuringKeyLoadWaitsForTheKeys()
    {
        QTemporaryDir dir;
        const DataPaths paths{dir.path() + "/data", dir.path() + "/cache"};
        const QString secretsFile = dir.path() + "/held.json";
        const auto rule34 = knownBooru("rule34.xxx");
        const auto open = [&](bool holding, HeldSecretStore **out) {
            auto store = std::make_unique<HeldSecretStore>(secretsFile);
            store->holding = holding;
            *out = store.get();
            auto backend = std::make_unique<Backend>(paths, std::move(store));
            QString err;
            if (!backend->open(&err))
                qFatal("backend open failed: %s", qPrintable(err));
            waitForBoorus(*backend);
            return backend;
        };
        HeldSecretStore *store = nullptr;
        {
            auto backend = open(false, &store);
            QVERIFY(runOn(*backend, &BooruRegistry::add, rule34, QByteArray()).ok);
            QVERIFY(store->set(secretKeys(rule34.id).userId, kUser));
            QVERIFY(store->set(secretKeys(rule34.id).apiKey, kKey));
        }
        auto backend = open(true, &store);
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("rule34.xxx/posts.xml"));
        });
        qobject_cast<GelbooruFetcher *>(backend->fetcher())
            ->setTestHostOverride(rule34.apiHost, QUrl(server.baseUrl()));
        std::optional<Result> result;
        backend->service<SourceService>()->searchOn(
            rule34.id, "a", {}, 0, panbooru::core::BlacklistList(),
            Reply([&result](const Result &r) { result = r; }));
        QTest::qWait(50);
        QVERIFY(!result);
        QCOMPARE(server.requests().size(), 0);
        store->release();
        QTRY_VERIFY(result);
        QVERIFY2(result->ok, qPrintable(result->message));
        QCOMPARE(server.requests().size(), 1);
        QCOMPARE(queryOf(server.requests().first()).queryItemValue("api_key"), kKey);
    }

    // A client destroyed while its request waits for the keys: the caller still gets an answer
    // (on its context), nothing is sent, nothing crashes. A destroyed context gets nothing.
    void clientDestroyedWhileWaitingForKeys()
    {
        QTemporaryDir dir;
        auto backend = slowKeychainBackend(dir, false);
        const auto safe = knownBooru("safebooru.org");
        backend->fetcher()->setDestinations({DestinationOptions::forProfile(safe)});
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        qobject_cast<GelbooruFetcher *>(backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(server.baseUrl()));

        QObject context;
        auto *goneContext = new QObject;
        bool goneCalled = false;
        auto *client = new GelbooruClient(*backend, safe);
        client->request({{"s", "post"}, {"q", "index"}}, goneContext,
                        [&](UpstreamResult) { goneCalled = true; });
        const UpstreamResult u = awaitUpstream([&](auto done) {
            client->request({{"s", "post"}, {"q", "index"}}, &context, done);
            delete client;
            delete goneContext;
        });
        QVERIFY(!u.ok);
        QCOMPARE(int(u.reason), int(UpstreamResult::Reason::Unavailable));
        QTest::qWait(50);
        QVERIFY(!goneCalled);
        QCOMPARE(server.requests().size(), 0);
    }

    // Like Gelbooru's: a stored key that is only half there, or unreadable, sends nothing.
    void partialBooruKeySendsNothing()
    {
        TestBackend tb;
        const auto safe = knownBooru("safebooru.org");
        tb.backend->fetcher()->setDestinations({DestinationOptions::forProfile(safe)});
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(server.baseUrl()));
        QVERIFY(tb.backend->secrets().set(secretKeys(safe.id).userId, kUser));
        GelbooruClient client(*tb.backend, safe);
        const UpstreamResult u = awaitUpstream([&](auto done) {
            client.request({{"s", "post"}, {"q", "index"}}, &client, done);
        });
        QCOMPARE(int(u.reason), int(UpstreamResult::Reason::Credentials));
        QCOMPARE(server.requests().size(), 0);
    }

    void tagEntitiesAreDecoded()
    {
        using panbooru::backend::gelbooru::decodeEntities;
        QCOMPARE(decodeEntities("girls&#039;_frontline"), QString("girls'_frontline"));
        QCOMPARE(decodeEntities("a&amp;b &quot;c&quot; &lt;d&gt; &#x27;e"), QString("a&b \"c\" <d> 'e"));
        QCOMPARE(decodeEntities("plain_tag"), QString("plain_tag"));
        QCOMPARE(decodeEntities("&bogus; &#0; &#xD800;"), QString("&bogus; &#0; &#xD800;"));
        const QJsonObject json{{"post", QJsonArray{QJsonObject{
                                    {"id", 1}, {"tags", "girls&#039;_frontline solo"},
                                    {"file_url", "https://img3.gelbooru.com/images/aa/bb/x.png"}}}}};
        const auto posts = panbooru::backend::gelbooru::normalizePosts(json);
        QCOMPARE(posts.size(), 1);
        QCOMPARE(posts.first().json.value("tags").toArray().first().toString(), QString("girls'_frontline"));
    }

    // ---- other boorus ----------------------------------------------------------------------

    void searchesAnotherBooru()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        addBooru(tb, server, "safebooru.org");
        const Result r = searchOn(tb, "safebooru.org", "{a ~ b}");
        QVERIFY2(r.ok, qPrintable(r.message));
        const QJsonObject data = r.data.toObject();
        QCOMPARE(data.value("total").toInteger(), 3852884);
        QCOMPARE(postIds(r).size(), 3);
        QCOMPARE(postIds(r).first(), QString("safebooru.org:7000100"));
        const QJsonObject first = data.value("posts").toArray().first().toObject();
        QCOMPARE(first.value("rating").toString(), QString("sensitive"));
        QVERIFY(first.value("mediaRef").toString().startsWith("r:"));
        QVERIFY(first.value("previewRef").toString().startsWith("r:"));
        QCOMPARE(tb.backend->postHashes().md5("safebooru.org:7000100"),
                 QString("44b684d3e13469bfcaefe087bf43983c"));
        // QML never sees upstream URLs.
        QVERIFY(!QJsonDocument(data).toJson().contains("safebooru.org/"));

        QCOMPARE(server.requests().size(), 1);
        const FakeRequest &req = server.requests().first();
        QCOMPARE(tagsSent(req), QString("( a ~ b )"));
        QVERIFY(!queryOf(req).hasQueryItem("json"));
        QCOMPARE(queryOf(req).queryItemValue("limit"), QString("20"));
        QVERIFY(!queryOf(req).hasQueryItem("api_key"));
    }

    // Posts carry their md5; the reply names the md5 of every post the local check removed.
    void otherBooruPostsCarryMd5AndDroppedNamesTheRest()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        addBooru(tb, server, "safebooru.org");
        const panbooru::core::BlacklistList list{{"lake"}, {}};
        const Result r = searchOn(tb, "safebooru.org", "sky", {}, list);
        QVERIFY2(r.ok, qPrintable(r.message));
        const QJsonObject data = r.data.toObject();
        const QJsonArray posts = data.value("posts").toArray();
        QCOMPARE(posts.size(), 2);
        QCOMPARE(posts.at(0).toObject().value("md5").toString(),
                 QString("44b684d3e13469bfcaefe087bf43983c"));
        QCOMPARE(posts.at(1).toObject().value("md5").toString(),
                 QString("8e575b77892425359b42c23566568baa"));
        QCOMPARE(data.value("dropped").toArray(), QJsonArray{"4ab23bae20ed743e137af8213e9a4ab5"});
        QCOMPARE(data.value("fetched").toInt(), 3);
    }

    void gelbooruPostsCarryMd5AndNoDropped()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        attach(tb, server);
        const auto r = searchOn(tb, "gelbooru", "video");
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(!r.data.toObject().contains("dropped"));
        const QJsonArray posts = r.data.toObject().value("posts").toArray();
        QVERIFY(!posts.isEmpty());
        QCOMPARE(posts.first().toObject().value("md5").toString(),
                 QString("0a1b2c3d4e5f60718293a4b5c6d7e8f9"));
    }

    void gelbooruPostsRememberTheirMd5()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        attach(tb, server);
        const auto r = searchOn(tb, "gelbooru", "video");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r).first(), QString("15358368")); // Gelbooru's keys stay bare ids
        QVERIFY(!tb.backend->postHashes().md5("15358368").isEmpty());
        QCOMPARE(QUrl::fromPercentEncoding(queryOf(server.requests().first()).queryItemValue("tags").toUtf8()),
                 QString("video"));
    }

    void unsupportedSendsNothing()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("tbib.org/posts.xml"));
        });
        addBooru(tb, server, "tbib.org");
        QCOMPARE(searchOn(tb, "tbib.org", "{a ~ b}").code, QString("BOORU_UNSUPPORTED"));
        QCOMPARE(tb.run(&SourceService::countOn, QString("tbib.org"), QString("{a ~ b}"),
                        QStringList()).code,
                 QString("BOORU_UNSUPPORTED"));
        QCOMPARE(server.requests().size(), 0);
        QVERIFY(searchOn(tb, "tbib.org", "a b").ok);
        QCOMPARE(server.requests().size(), 1);
    }

    void switchedOffSendsNothing()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        addBooru(tb, server, "safebooru.org");
        addBooru(tb, server, "rule34.xxx");
        auto *source = tb.svc<SourceService>();
        QVERIFY(source->clientFor("safebooru.org"));
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        QVERIFY(!source->clientFor("safebooru.org"));
        QVERIFY(!source->clientFor("nowhere.example"));
        for (const QString booru : {"safebooru.org", "nowhere.example", "rule34.xxx"}) {
            // Off, never added, and needing a key that isn't stored.
            const Result r = searchOn(tb, booru, "a");
            QCOMPARE(r.code, QString("BOORU_UNAVAILABLE"));
            QVERIFY(!r.retryable);
            QCOMPARE(tb.run(&SourceService::countOn, booru, QString("a"), QStringList()).code,
                     QString("BOORU_UNAVAILABLE"));
            QCOMPARE(tb.run(&SourceService::tagsOn, booru, QStringList{"a"}).code,
                     QString("BOORU_UNAVAILABLE"));
            QCOMPARE(tb.run(&SourceService::autocompleteOn, booru, QString("a")).code,
                     QString("BOORU_UNAVAILABLE"));
            QCOMPARE(tb.run(&SourceService::dateBoundsOn, booru, QString("2026-01-01"), QString(),
                            QString("UTC"))
                         .code,
                     QString("BOORU_UNAVAILABLE"));
            QCOMPARE(svc::post(svc::be(tb), booru + ":5").code, QString("BOORU_UNAVAILABLE"));
        }
        QCOMPARE(svc::post(svc::be(tb), "safebooru.org:abc").code, QString("BAD_REQUEST"));
        QCOMPARE(server.requests().size(), 0);

        // Switched on again, it works.
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("safebooru.org"), true).ok);
        QVERIFY(searchOn(tb, "safebooru.org", "a").ok);
        QCOMPARE(server.requests().size(), 1);
    }

    void postByKey()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(xmlPosts(1, {xmlPost("safebooru.org", 42, "g", "sky",
                                                    "0123456789abcdef0123456789abcdef")}));
        });
        addBooru(tb, server, "safebooru.org");
        const Result r = svc::post(svc::be(tb), "safebooru.org:42");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("post").toObject().value("id").toString(),
                 QString("safebooru.org:42"));
        QCOMPARE(queryOf(server.requests().first()).queryItemValue("id"), QString("42"));
    }

    // A safe workspace searches Gelbooru only: no request goes to another booru, even one with
    // General posts.
    void safeWorkspaceSearchesGelbooruOnly()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(xmlPosts(
                1, {xmlPost("safebooru.org", 2, "general", "sky", "00000000000000000000000000000002")}));
        });
        addBooru(tb, server, "safebooru.org");
        QVERIFY(searchOn(tb, "safebooru.org", "sky").ok);
        QCOMPARE(server.requests().size(), 1);
        tb.backend->setSafeMode(true);
        const Result refused = searchOn(tb, "safebooru.org", "sky");
        QCOMPARE(refused.code, QString("BOORU_UNAVAILABLE"));
        QCOMPARE(refused.message, QString("Safe workspaces search Gelbooru only"));
        QCOMPARE(server.requests().size(), 1);
    }

    // In a safe workspace a post whose file is saved from another booru under a rating other
    // than General is left out (the media layer would refuse that item); a General copy is used.
    void safeWorkspaceDropsPostsWithAnUnsafeCopy()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &r) {
            if (queryOf(r).queryItemValue("s") != "post")
                return FakeResponse::json(200, R"({"@attributes":{"count":0}})");
            const QJsonObject sample = QJsonDocument::fromJson(fixture("posts.json"))
                                           .object()
                                           .value("post")
                                           .toArray()
                                           .first()
                                           .toObject();
            QJsonArray posts;
            for (int id : {1, 2}) {
                QJsonObject p = sample;
                p.insert("id", id);
                p.insert("md5", QStringLiteral("%1").arg(id, 32, 10, QLatin1Char('0')));
                p.insert("rating", "general");
                posts.append(p);
            }
            return FakeResponse::json(
                200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", 2}}},
                                               {"post", posts}})
                         .toJson(QJsonDocument::Compact));
        });
        attach(tb, server);
        addBooru(tb, server, "safebooru.org");
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                           "snapshot_id, source, remote_id, retention_state, md5) values "
                           "('risky','h1',1,0,'snap-risky','safebooru.org','91','kept',"
                           "'00000000000000000000000000000001'), "
                           "('fine','h2',1,0,'snap-fine','safebooru.org','92','kept',"
                           "'00000000000000000000000000000002')"));
            QVERIFY(q.exec("insert into post_snapshots (id, item_id, snapshot, source, remote_id, "
                           "fetched_at) values "
                           "('snap-risky','risky','{\"rating\":\"questionable\"}','safebooru.org',"
                           "'91',0), "
                           "('snap-fine','fine','{\"rating\":\"general\"}','safebooru.org','92',0)"));
        });
        Result r = searchOn(tb, "gelbooru", "sky");
        QCOMPARE(postIds(r), (QStringList{"1", "2"}));

        tb.backend->setSafeMode(true);
        r = searchOn(tb, "gelbooru", "sky");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), QStringList{"2"});
        QCOMPARE(r.data.toObject().value("posts").toArray().first().toObject().value("mediaRef")
                     .toString(),
                 QString("i:fine"));
    }

    // G33: what a safe workspace's search hands out can be loaded there. The post was saved while
    // it was rated Sensitive and is General now; the media layer goes by the saved rating.
    void safeWorkspaceSearchHandsOutNoRefusedMedia()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &r) {
            if (queryOf(r).queryItemValue("s") != "post")
                return FakeResponse::json(200, R"({"@attributes":{"count":0}})");
            QJsonObject p = QJsonDocument::fromJson(fixture("posts.json"))
                                .object()
                                .value("post")
                                .toArray()
                                .first()
                                .toObject();
            p.insert("id", 3);
            p.insert("rating", "general");
            return FakeResponse::json(
                200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", 1}}},
                                               {"post", QJsonArray{p}}})
                         .toJson(QJsonDocument::Compact));
        });
        attach(tb, server);
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                           "snapshot_id, source, remote_id, retention_state) values "
                           "('mine','h3',1,0,'snap-mine','gelbooru','3','kept')"));
            QVERIFY(q.exec("insert into post_snapshots (id, item_id, snapshot, source, remote_id, "
                           "fetched_at) values "
                           "('snap-mine','mine','{\"rating\":\"sensitive\"}','gelbooru','3',0)"));
        });
        const auto loads = [&](const QString &ref) {
            const MediaRef parsed = MediaRef::parse(ref);
            if (parsed.kind != MediaRef::Kind::Item)
                return tb.backend->ratings().isSafeRef(ref);
            bool safe = false;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                safe = panbooru::backend::library::isSafeItem(db, parsed.itemId);
            });
            return safe;
        };
        tb.backend->setSafeMode(true);
        const Result r = searchOn(tb, "gelbooru", "sky");
        QVERIFY2(r.ok, qPrintable(r.message));
        // Left out or shown from the reply's own files: both are fine, a refused tile is not.
        for (const QJsonValue &v : r.data.toObject().value("posts").toArray())
            for (const char *key : {"mediaRef", "previewRef"}) {
                const QString ref = v.toObject().value(QLatin1String(key)).toString();
                QVERIFY2(loads(ref), qPrintable(QLatin1String(key) + " is refused: " + ref));
            }
    }

    void ratingsAreCheckedLocally()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("rule34.xxx/posts.xml"));
        });
        addBooru(tb, server, "rule34.xxx");
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").userId, "7"));
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").apiKey, "KEY7"));
        // The site's index lags: it returns questionable and explicit posts for a query that
        // excludes them.
        Result r = searchOn(tb, "rule34.xxx", "cloud", {"sensitive"});
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), QStringList());
        QCOMPARE(r.data.toObject().value("total").toInteger(), 9182736);
        const QString sent = tagsSent(server.requests().last());
        QVERIFY2(sent.contains("-rating:questionable") && sent.contains("-rating:explicit"),
                 qPrintable(sent));
        QVERIFY(!sent.contains("rating:sensitive"));

        r = searchOn(tb, "rule34.xxx", "cloud", {"questionable"});
        QCOMPARE(postIds(r).size(), 2);
        for (const QJsonValue &p : r.data.toObject().value("posts").toArray())
            QCOMPARE(p.toObject().value("rating").toString(), QString("questionable"));
        // No restriction: everything the site sent.
        QCOMPARE(postIds(searchOn(tb, "rule34.xxx", "cloud")).size(), 3);
    }

    void blacklistIsCheckedLocally()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(xmlPosts(
                3, {xmlPost("safebooru.org", 1, "s", "sky flower", "00000000000000000000000000000001"),
                    xmlPost("safebooru.org", 2, "s", "sky {odd", "00000000000000000000000000000002"),
                    xmlPost("safebooru.org", 3, "s", "sky tree", "00000000000000000000000000000003")}));
        });
        addBooru(tb, server, "safebooru.org");
        const panbooru::core::BlacklistList list{{"flower", "{odd"}, {}};
        Result r = searchOn(tb, "safebooru.org", "sky", {}, list);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), QStringList{"safebooru.org:3"});
        // `{odd` can't be written for this booru: it is only checked here.
        QCOMPARE(tagsSent(server.requests().last()), QString("sky -flower"));

        // A query asking for a blacklisted tag wins, as on Gelbooru: it is neither sent nor
        // checked here.
        r = searchOn(tb, "safebooru.org", "flower", {}, list);
        QCOMPARE(postIds(r), (QStringList{"safebooru.org:1", "safebooru.org:3"}));
        QCOMPARE(tagsSent(server.requests().last()), QString("flower"));
    }

    // ---- searches with matched tags ----------------------------------------------------------

    void knownTagsTakeOneSearch()
    {
        TestBackend tb;
        MatchSite site;
        site.posts = {{"hatsune_miku -clouds sort:score", MatchSite::page(1, "hatsune_miku")}};
        addBooru(tb, site.server, "safebooru.org");
        know(tb, "miku", "hatsune_miku");
        know(tb, "sky", "clouds");
        know(tb, "gone", "");
        const Result r = searchMatched(tb, "miku -sky -gone sort:score");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), QStringList{"safebooru.org:1"});
        QCOMPARE(tagsUsed(r),
                 (QJsonObject{{"miku", "hatsune_miku"}, {"sky", "clouds"}, {"gone", ""}}));
        QCOMPARE(site.server.requests().size(), 1);
    }

    void unknownTagIsSearchedAgainWithItsMatch()
    {
        TestBackend tb;
        MatchSite site;
        site.tags = {{"hatsune_miku", 5}};
        site.posts = {{"hatsune-miku cat", MatchSite::page(1, "cat")},
                      {"hatsune_miku cat", MatchSite::page(2, "hatsune_miku cat")}};
        site.holdTags = true;
        addBooru(tb, site.server, "safebooru.org");
        know(tb, "kitty", "cat");
        int replies = 0;
        Result r;
        tb.svc<SourceService>()->searchMatchedOn("safebooru.org", "hatsune-miku kitty", {}, 0,
                                                 panbooru::core::BlacklistList(),
                                                 [&](const Result &result) {
                                                     ++replies;
                                                     r = result;
                                                 });
        // Both are out at once; the answer to the typed search is held.
        QTRY_COMPARE(site.server.held(), 1);
        QTRY_COMPARE(site.searches(), QStringList{"hatsune-miku cat"});
        QTest::qWait(100);
        QCOMPARE(replies, 0);
        site.holdTags = false;
        site.server.release();
        QTRY_COMPARE(replies, 1);
        QCOMPARE(postIds(r), QStringList{"safebooru.org:2"});
        QCOMPARE(site.searches(), (QStringList{"hatsune-miku cat", "hatsune_miku cat"}));
        QCOMPARE(tagsUsed(r), (QJsonObject{{"hatsune-miku", "hatsune_miku"}, {"kitty", "cat"}}));
        QTest::qWait(50);
        QCOMPARE(replies, 1);
        // Known from now on.
        QVERIFY(searchMatched(tb, "hatsune-miku").ok);
        QCOMPARE(site.searches().mid(2), QStringList{"hatsune_miku"});
    }

    void unknownTagWithTheSameNameKeepsTheFirstAnswer()
    {
        TestBackend tb;
        MatchSite site;
        site.tags = {{"sky", 5}};
        site.posts = {{"sky", MatchSite::page(1, "sky")}};
        addBooru(tb, site.server, "safebooru.org");
        const Result r = searchMatched(tb, "sky");
        QCOMPARE(postIds(r), QStringList{"safebooru.org:1"});
        QCOMPARE(tagsUsed(r), (QJsonObject{{"sky", "sky"}}));
        QCOMPARE(site.searches(), QStringList{"sky"});
        QCOMPARE(site.lookups(), QStringList{"sky"});
    }

    // The booru can't be asked for the tag: searched as typed, and not held again the next time.
    void failedLookupKeepsTheTypedSearch()
    {
        TestBackend tb;
        MatchSite site;
        site.tagStatus = 404;
        site.posts = {{"sky", MatchSite::page(1, "sky")}};
        addBooru(tb, site.server, "safebooru.org");
        for (int i = 0; i < 2; ++i) {
            const Result r = searchMatched(tb, "sky");
            QCOMPARE(postIds(r), QStringList{"safebooru.org:1"});
            QCOMPARE(tagsUsed(r), (QJsonObject{{"sky", "sky"}}));
            QCOMPARE(site.lookups(), QStringList{"sky"});
        }
        QCOMPARE(stored(tb), 0);
    }

    void missingRequiredTagFails_data()
    {
        QTest::addColumn<bool>("known");
        QTest::newRow("known") << true;
        QTest::newRow("looked up") << false;
    }
    void missingRequiredTagFails()
    {
        QFETCH(bool, known);
        TestBackend tb;
        MatchSite site;
        addBooru(tb, site.server, "safebooru.org");
        know(tb, "cat", "cats");
        if (known)
            know(tb, "gone", "");
        const Result r = searchMatched(tb, "cat gone");
        QVERIFY(!r.ok);
        QCOMPARE(r.code, QString("BOORU_MISSING_TAG"));
        QCOMPARE(r.message, QString("Safebooru has no tag gone"));
        QCOMPARE(r.extra.value("missing").toArray(), QJsonArray{"gone"});
        QCOMPARE(r.extra.value("tagsUsed").toObject(),
                 (QJsonObject{{"cat", "cats"}, {"gone", ""}}));
        // Only the typed search, sent before the miss was known.
        QCOMPARE(site.searches(), known ? QStringList() : QStringList{"cats gone"});
    }

    void missingAlternativesAreLeftOut()
    {
        TestBackend tb;
        MatchSite site;
        addBooru(tb, site.server, "safebooru.org");
        know(tb, "a", "a");
        know(tb, "missing", "");
        know(tb, "gone", "");
        const Result r = searchMatched(tb, "{a ~ missing}");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(site.searches(), QStringList{"a"});
        QCOMPARE(searchMatched(tb, "a {gone ~ missing}").extra.value("missing").toArray(),
                 (QJsonArray{"gone", "missing"}));
    }

    // A typed search that fails or that the booru can't run doesn't decide.
    void theMatchedSearchDecides()
    {
        TestBackend tb;
        MatchSite site;
        site.tags = {{"a", 5}};
        addBooru(tb, site.server, "tbib.org"); // no OR
        const Result r = searchMatched(tb, "{a ~ b}", {}, 0, {}, "tbib.org");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(site.searches(), QStringList{"a"});
        QCOMPARE(searchMatched(tb, "{a ~", {}, 0, {}, "tbib.org").code,
                 QString("BOORU_UNSUPPORTED"));
    }

    void matchedBlacklist()
    {
        TestBackend tb;
        MatchSite site;
        const QString kSite = "safebooru.org";
        site.tags = {{"new", 5}};
        site.posts = {{"cat -blood -new",
                       xmlPosts(4, {xmlPost(kSite, 1, "g", "cat", QString(32, '1')),
                                    xmlPost(kSite, 2, "g", "cat gore", QString(32, '2')),
                                    xmlPost(kSite, 3, "g", "cat blood", QString(32, '3')),
                                    xmlPost(kSite, 4, "g", "cat gone", QString(32, '4'))})}};
        addBooru(tb, site.server, "safebooru.org");
        know(tb, "cat", "cat");
        know(tb, "gore", "blood");
        know(tb, "gone", "");
        const panbooru::core::BlacklistList list{{"gore", "gone", "new", "{odd"}, {}};
        const Result r = searchMatched(tb, "cat", list);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), QStringList{"safebooru.org:1"});
        QCOMPARE(site.searches(), QStringList{"cat -blood -new"}); // no second search
        // The unknown one is looked up for next time.
        QTRY_COMPARE(stored(tb), 4);
        QCOMPARE(site.lookups(), QStringList{"new"});

        // The query asks for a blacklisted tag: it wins under the booru's name too.
        QVERIFY(searchMatched(tb, "gore", list).ok);
        QCOMPARE(site.searches().last(), QString("blood -new"));
    }

    // G27: a blacklisted tag's stored match goes on hiding its posts once it is due for a new
    // lookup.
    void blacklistKeepsHidingWhileItsMatchIsRefreshed()
    {
        TestBackend tb;
        MatchSite site;
        const QString kSite = "safebooru.org";
        site.tags = {{"cat", 5}, {"blood_splatter", 5}};
        const QByteArray cat = xmlPost(kSite, 1, "g", "cat", QString(32, '1'));
        const QByteArray blood = xmlPost(kSite, 2, "g", "cat blood_splatter", QString(32, '2'));
        site.posts = {{"cat -blood_splatter", xmlPosts(1, {cat})},
                      {"cat -blood_splatter -blood-splatter", xmlPosts(1, {cat})},
                      {"cat -blood-splatter -blood_splatter", xmlPosts(1, {cat})},
                      {"cat -blood-splatter", xmlPosts(2, {cat, blood})}};
        addBooru(tb, site.server, kSite);
        know(tb, "cat", "cat");
        know(tb, "blood-splatter", "blood_splatter");
        const panbooru::core::BlacklistList list{{"blood-splatter"}, {}};
        QCOMPARE(postIds(searchMatched(tb, "cat", list)), QStringList{"safebooru.org:1"});
        age(tb, "blood-splatter");
        const Result r = searchMatched(tb, "cat", list);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), QStringList{"safebooru.org:1"});
    }

    // G28: a stored match that is due for a new lookup stays in use while the tag API is down.
    void knownMatchOutlivesAFailedRefresh_data()
    {
        QTest::addColumn<QString>("query");
        QTest::newRow("required") << "hatsune-miku";
        QTest::newRow("excluded") << "cat -hatsune-miku";
    }
    void knownMatchOutlivesAFailedRefresh()
    {
        QFETCH(QString, query);
        TestBackend tb;
        MatchSite site;
        const QString kSite = "safebooru.org";
        const QByteArray cat = xmlPost(kSite, 1, "g", "cat", QString(32, '1'));
        const QByteArray miku = xmlPost(kSite, 2, "g", "cat hatsune_miku", QString(32, '2'));
        // The site has no tag hatsune-miku: requiring it finds nothing, excluding it does nothing.
        site.posts = {{"hatsune_miku", xmlPosts(1, {miku})},
                      {"cat -hatsune_miku", xmlPosts(1, {cat})},
                      {"cat -hatsune-miku", xmlPosts(2, {cat, miku})}};
        addBooru(tb, site.server, kSite);
        know(tb, "cat", "cat");
        know(tb, "hatsune-miku", "hatsune_miku");
        const QStringList before = postIds(searchMatched(tb, query));
        QCOMPARE(before.size(), 1);
        age(tb, "hatsune-miku");
        site.tagStatus = 404;
        const Result r = searchMatched(tb, query);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), before);
    }

    // G30: `-tag` or `rating:` as one alternative of an OR group doesn't exclude or ask for it on
    // every post, so the blacklist stays on.
    void alternativesDoNotSwitchTheBlacklistOff_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<bool>("matched");
        QTest::addColumn<QStringList>("tags");
        QTest::addColumn<QStringList>("ratings");
        QTest::newRow("excluded tag") << "{cat ~ -gore}" << false << QStringList{"gore"}
                                      << QStringList();
        QTest::newRow("excluded tag, matched")
            << "{cat ~ -gore ~ dog}" << true << QStringList{"gore"} << QStringList();
        QTest::newRow("rating") << "{rating:general ~ cat}" << false << QStringList()
                                << QStringList{"explicit"};
    }
    void alternativesDoNotSwitchTheBlacklistOff()
    {
        QFETCH(QString, query);
        QFETCH(bool, matched);
        QFETCH(QStringList, tags);
        QFETCH(QStringList, ratings);
        const QString kSite = "safebooru.org";
        TestBackend tb;
        FakeHttpServer server([&](const FakeRequest &) {
            // Both posts fit the query; the second one is blacklisted by tag and by rating.
            return xmlResponse(xmlPosts(2, {xmlPost(kSite, 1, "s", "cat", QString(32, '1')),
                                            xmlPost(kSite, 2, "e", "cat gore", QString(32, '2'))}));
        });
        addBooru(tb, server, kSite);
        for (const char *tag : {"cat", "gore", "dog"})
            know(tb, tag, tag);
        const panbooru::core::BlacklistList list{tags, ratings};
        const Result r = matched ? searchMatched(tb, query, list)
                                 : searchOn(tb, kSite, query, {}, list);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(postIds(r), QStringList{"safebooru.org:1"});
    }

    // Only a typed tag wins over the blacklist: one the query has through a match stays hidden.
    void blacklistedMatchStaysHidden_data()
    {
        QTest::addColumn<QString>("blacklisted");
        QTest::addColumn<QString>("itsMatch");
        QTest::newRow("looked up") << "saber_(fate)" << "saber_(fate)";
        QTest::newRow("unknown") << "saber_(fate)" << QString();
        QTest::newRow("through a match too") << "sabre" << "saber_(fate)";
    }
    void blacklistedMatchStaysHidden()
    {
        QFETCH(QString, blacklisted);
        QFETCH(QString, itsMatch);
        for (const QString &booru : {QString("safebooru.org"), QString("gelbooru")}) {
            TestBackend tb;
            MatchSite site;
            site.tags = {{"saber_(fate)", 5}};
            if (booru == "gelbooru")
                attach(tb, site.server);
            else
                addBooru(tb, site.server, booru);
            know(tb, "saber", "saber_(fate)", booru);
            know(tb, "cat", "cat", booru);
            if (!itsMatch.isEmpty())
                know(tb, blacklisted, itsMatch, booru);
            const panbooru::core::BlacklistList list{{blacklisted}, {}};
            // Nothing can be left: an empty last page, without asking for posts.
            const Result r = searchMatched(tb, "cat saber", list, 0, {}, booru);
            QVERIFY2(r.ok, qPrintable(r.message));
            QCOMPARE(postIds(r), QStringList());
            QCOMPARE(r.data.toObject().value("fetched").toInt(-1), 0);
            QCOMPARE(tagsUsed(r), (QJsonObject{{"saber", "saber_(fate)"}, {"cat", "cat"}}));
            QCOMPARE(site.searches(), QStringList());
            if (booru == "gelbooru")
                continue;
            const QString sent = "( saber_(fate) ~ cat ) -saber_(fate)";
            site.posts = {{sent, xmlPosts(2, {xmlPost(booru, 1, "g", "cat saber_(fate)",
                                                      QString(32, '1')),
                                              xmlPost(booru, 2, "g", "cat", QString(32, '2'))})}};
            QCOMPARE(postIds(searchMatched(tb, "{saber ~ cat}", list)),
                     QStringList{"safebooru.org:2"});
            QCOMPARE(site.searches(), QStringList{sent});
            // Typed, the tag wins.
            QVERIFY(searchMatched(tb, blacklisted + " cat", list).ok);
            QVERIFY(!site.searches().at(1).contains('-'));
        }
    }

    void missingNamesTheTagsNotLookedUp()
    {
        TestBackend tb;
        MatchSite site;
        addBooru(tb, site.server, "safebooru.org");
        know(tb, "gone", "");
        const Result r = searchMatched(tb, "gone sky");
        QCOMPARE(r.code, QString("BOORU_MISSING_TAG"));
        QCOMPARE(r.extra.value("tagsUsed").toObject(), (QJsonObject{{"gone", ""}, {"sky", "sky"}}));
    }

    void switchedOffWhileHeldAnswersOnce()
    {
        TestBackend tb;
        MatchSite site;
        site.holdTags = true;
        site.posts = {{"a_b", MatchSite::page(1, "a_b")}};
        addBooru(tb, site.server, "safebooru.org");
        int replies = 0;
        tb.svc<SourceService>()->searchMatchedOn("safebooru.org", "a_b", {}, 0,
                                                 panbooru::core::BlacklistList(),
                                                 [&](const Result &) { ++replies; });
        QTRY_COMPARE(site.server.held(), 1);
        QTRY_COMPARE(site.searches().size(), 1);
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        site.holdTags = false;
        site.server.release();
        QTRY_COMPARE(replies, 1);
        QTest::qWait(150);
        QCOMPARE(replies, 1);
        QCOMPARE(site.server.requests().size(), 2); // nothing is asked of a booru that is off
    }

    void unknownBlacklistTagsAreCapped()
    {
        TestBackend tb;
        MatchSite site;
        addBooru(tb, site.server, "safebooru.org");
        tb.svc<SourceService>()->tagMatcher().setBackgroundGapMs(0);
        know(tb, "cat", "cat");
        panbooru::core::BlacklistList list;
        for (int i = 0; i < 25; ++i) {
            list.tags << QStringLiteral("t%1").arg(i);
            site.tags.insert(list.tags.last(), 5);
        }
        QVERIFY(searchMatched(tb, "cat", list).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stored(tb), 21, 20'000);
        QTest::qWait(300);
        QCOMPARE(site.lookups(), list.tags.first(20));
        QVERIFY(searchMatched(tb, "cat", list).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stored(tb), 26, 20'000);
        QCOMPARE(site.lookups(), list.tags);
    }

    // The pages of one result are asked with one query, whatever is stored meanwhile.
    void laterPagesKeepTheirQuery()
    {
        TestBackend tb;
        MatchSite site;
        addBooru(tb, site.server, "safebooru.org");
        know(tb, "miku", "hatsune_miku");
        know(tb, "gore", "blood");
        know(tb, "gone", "");
        const panbooru::core::BlacklistList list{{"gore", "gone"}, {}};
        const QJsonObject matched =
            searchMatched(tb, "miku dog_", list).data.toObject().value("matched").toObject();
        QVERIFY(matched.isEmpty()); // dog_ is missing
        know(tb, "dog_", "dog");
        const Result first = searchMatched(tb, "miku dog_", list);
        QCOMPARE(site.searches().last(), QString("hatsune_miku dog -blood"));
        know(tb, "miku", "");
        know(tb, "dog_", "");
        know(tb, "gore", "guts");
        site.posts = {{"hatsune_miku dog -blood",
                       xmlPosts(2, {xmlPost("safebooru.org", 1, "g", "gone", QString(32, '1')),
                                    xmlPost("safebooru.org", 2, "g", "cat", QString(32, '2'))})}};
        const auto requests = site.server.requests().size();
        const Result second =
            searchMatched(tb, "miku dog_", list, 1,
                          first.data.toObject().value("matched").toObject());
        QVERIFY2(second.ok, qPrintable(second.message));
        QCOMPARE(site.server.requests().size(), requests + 1);
        QCOMPARE(site.searches().last(), QString("hatsune_miku dog -blood"));
        QCOMPARE(queryOf(site.server.requests().last()).queryItemValue("pid"), QString("1"));
        QCOMPARE(postIds(second), QStringList{"safebooru.org:2"});
        QCOMPARE(tagsUsed(second), tagsUsed(first));
        QCOMPARE(second.data.toObject().value("matched"), first.data.toObject().value("matched"));
    }

    void gelbooruIsMatchedToo()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, fixture("posts.json"));
        });
        attach(tb, server);
        know(tb, "miku", "hatsune_miku", "gelbooru");
        know(tb, "gore", "blood", "gelbooru");
        know(tb, "gone", "", "gelbooru");
        const Result r =
            searchMatched(tb, "miku -gone", {{"gore", "gone"}, {}}, 0, {}, "gelbooru");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(server.requests().size(), 1);
        QCOMPARE(tagsSent(server.requests().first()), QString("hatsune_miku -blood"));
        QCOMPARE(searchMatched(tb, "gone", {}, 0, {}, "gelbooru").message,
                 QString("Gelbooru has no tag gone"));
    }

    void matchedSearchOnAnUnusableBooru()
    {
        TestBackend tb;
        QCOMPARE(searchMatched(tb, "sky").code, QString("BOORU_UNAVAILABLE"));
    }

    void savedElsewhereUsesItemRef()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        addBooru(tb, server, "safebooru.org");
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                           "snapshot_id, source, remote_id, retention_state, md5) values "
                           "('item-1','h',1,0,'snap','gelbooru','99','kept',"
                           "'44b684d3e13469bfcaefe087bf43983c')"));
        });
        const Result r = searchOn(tb, "safebooru.org", "");
        const QJsonArray posts = r.data.toObject().value("posts").toArray();
        QCOMPARE(posts.at(0).toObject().value("id").toString(), QString("safebooru.org:7000100"));
        QCOMPARE(posts.at(0).toObject().value("mediaRef").toString(), QString("i:item-1"));
        QVERIFY(posts.at(1).toObject().value("mediaRef").toString().startsWith("r:"));
    }

    /// Rule34.xxx: one request with `fields=tag_info` fills the cache with all of a post's tags.
    void postTagsFillTheCache()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &req) {
            const QUrlQuery q = queryOf(req);
            if (q.queryItemValue("fields") != "tag_info" || q.queryItemValue("id") == "404")
                return FakeResponse::json(200, ""); // no such post: an empty body
            const QJsonArray info{
                QJsonObject{{"tag", "sky"}, {"type", "tag"}, {"count", 70}},
                QJsonObject{{"tag", "ann"}, {"type", "artist"}, {"count", 3}},
                QJsonObject{{"tag", "bo&#039;s"}, {"type", "character"}, {"count", 2}},
                QJsonObject{{"tag", "odd"}, {"type", "ambiguous"}, {"count", 1}}};
            return FakeResponse::json(
                200, QJsonDocument(QJsonArray{QJsonObject{{"id", 5}, {"tag_info", info}}})
                         .toJson(QJsonDocument::Compact));
        });
        addBooru(tb, server, "rule34.xxx");
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").userId, "7"));
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").apiKey, "KEY7"));
        auto *source = tb.svc<SourceService>();
        QVERIFY(source->hasPostTagInfo("rule34.xxx"));
        QVERIFY(!source->hasPostTagInfo("gelbooru"));
        const auto cache = [&](const QString &key, const QStringList &names) {
            std::optional<bool> out;
            source->cachePostTags(key, names, false, this, [&](bool ok) { out = ok; });
            if (!QTest::qWaitFor([&] { return out.has_value(); }, 5000))
                return false;
            return *out;
        };
        QVERIFY(cache("rule34.xxx:5", {"sky", "ann", "bo's"}));
        QCOMPARE(server.requests().size(), 1);
        const QUrlQuery asked = queryOf(server.requests().at(0));
        QCOMPARE(asked.queryItemValue("s"), QString("post"));
        QCOMPARE(asked.queryItemValue("id"), QString("5"));
        QCOMPARE(asked.queryItemValue("json"), QString("1"));
        QCOMPARE(asked.queryItemValue("api_key"), QString("KEY7"));

        QHash<QString, QPair<QString, qint64>> rows;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select name, category, count from source_tags where source = "
                           "'rule34.xxx'"));
            while (q.next())
                rows.insert(q.value(0).toString(), {q.value(1).toString(), q.value(2).toLongLong()});
        });
        QCOMPARE(rows.value("sky"), (QPair<QString, qint64>("general", 70)));
        QCOMPARE(rows.value("ann"), (QPair<QString, qint64>("artist", 3)));
        QCOMPARE(rows.value("bo's"), (QPair<QString, qint64>("character", 2)));
        QCOMPARE(rows.value("odd"), (QPair<QString, qint64>("unknown", 1)));

        // Cached: neither the post nor the names are asked again.
        QVERIFY(cache("rule34.xxx:5", {"sky", "ann"}));
        const Result r = tb.run(&SourceService::tagsOn, QString("rule34.xxx"),
                                QStringList{"sky", "ann", "bo's"});
        QCOMPARE(r.data.toObject().value("tags").toArray().size(), 3);
        QCOMPARE(server.requests().size(), 1);

        // A post that is gone answers ok with nothing stored; a booru without tag info is no
        // such booru.
        QVERIFY(cache("rule34.xxx:404", {"new"}));
        QCOMPARE(server.requests().size(), 2);
        QVERIFY(!cache("safebooru.org:5", {"x"}));
        QVERIFY(!cache("5", {"x"}));
    }

    /// One post's tags are out at once; then the newest asked for itself, then the newest
    /// neighbour; beyond six waiting the oldest neighbour is dropped.
    void postTagsNewestFirst()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &req) {
            if (queryOf(req).queryItemValue("id") == "1") {
                FakeResponse r;
                r.hang = true; // out until the timeout: the rest queue behind it
                return r;
            }
            return FakeResponse::json(200, "[]");
        });
        addBooru(tb, server, "rule34.xxx");
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").userId, "7"));
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").apiKey, "KEY7"));
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())->setTransferTimeoutMs(1500);
        auto *source = tb.svc<SourceService>();
        QHash<QString, bool> answers;
        const auto ask = [&](const QString &id, bool ahead) {
            source->cachePostTags("rule34.xxx:" + id, {"t" + id}, ahead, this,
                                  [&answers, id](bool ok) { answers.insert(id, ok); });
        };
        ask("1", false);
        QTRY_COMPARE(server.requests().size(), 1);
        for (const char *id : {"2", "3", "4", "5", "6", "7"})
            ask(id, true);
        ask("8", false);
        QTRY_COMPARE_WITH_TIMEOUT(answers.size(), 8, 10000);
        QCOMPARE(answers.value("1"), false); // timed out
        QCOMPARE(answers.value("2"), false); // dropped
        QStringList order;
        for (const FakeRequest &req : server.requests())
            order << queryOf(req).queryItemValue("id");
        QCOMPARE(order, (QStringList{"1", "8", "7", "6", "5", "4", "3"}));
        for (const char *id : {"3", "4", "5", "6", "7", "8"})
            QVERIFY(answers.value(id));
    }

    void tagsAskOneByOne()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &req) {
            const QString name = queryOf(req).queryItemValue("name", QUrl::FullyDecoded);
            // These sites answer a confusing lookup with unrelated tags.
            QList<std::tuple<QString, int, qint64>> tags{{"unrelated", 0, 99}};
            if (name == "b")
                tags.append({"b", 4, 12});
            return xmlResponse(xmlTags(tags));
        });
        addBooru(tb, server, "safebooru.org");
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert into source_tags (source, name, category, count, fetched_at) values "
                      "('gelbooru', 'a', 'artist', 5, ?)");
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            QVERIFY(q.exec());
        });
        Result r = tb.run(&SourceService::tagsOn, QString("safebooru.org"), QStringList{"a", "b", "c"});
        QVERIFY2(r.ok, qPrintable(r.message));
        QJsonArray tags = r.data.toObject().value("tags").toArray();
        QCOMPARE(tags.size(), 2);
        QCOMPARE(tags.at(0).toObject().value("name").toString(), QString("a"));
        QCOMPARE(tags.at(0).toObject().value("category").toString(), QString("artist"));
        QVERIFY(tags.at(0).toObject().value("count").isNull()); // unknown on this booru
        QCOMPARE(tags.at(1).toObject().value("name").toString(), QString("b"));
        QCOMPARE(tags.at(1).toObject().value("category").toString(), QString("character"));
        QCOMPARE(tags.at(1).toObject().value("count").toInteger(), 12);

        QStringList asked;
        for (const FakeRequest &req : server.requests()) {
            QVERIFY(!queryOf(req).hasQueryItem("names"));
            asked << queryOf(req).queryItemValue("name");
        }
        asked.sort();
        QCOMPARE(asked, (QStringList{"b", "c"}));

        QHash<QString, QPair<QString, qint64>> rows;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select name, category, count from source_tags where source = "
                           "'safebooru.org'"));
            while (q.next())
                rows.insert(q.value(0).toString(), {q.value(1).toString(), q.value(2).toLongLong()});
        });
        QCOMPARE(rows.size(), 3); // a, b and the miss c; nothing for "unrelated"
        QCOMPARE(rows.value("a"), (QPair<QString, qint64>("artist", -1)));
        QCOMPARE(rows.value("b"), (QPair<QString, qint64>("character", 12)));

        // All cached, misses too: no request.
        r = tb.run(&SourceService::tagsOn, QString("safebooru.org"), QStringList{"a", "b", "c"});
        QCOMPARE(r.data.toObject().value("tags").toArray().size(), 2);
        QCOMPARE(server.requests().size(), 2);
    }

    void tagLookupsAreCappedPerBooru()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        addBooru(tb, server, "safebooru.org");
        QStringList names;
        for (int i = 0; i < 10; ++i)
            names << QStringLiteral("t%1").arg(i);
        tb.svc<SourceService>()->tagsOn("safebooru.org", names, Reply([](const Result &) {}));
        QTRY_COMPARE(server.requests().size(), 4);
        QTest::qWait(300);
        QCOMPARE(server.requests().size(), 4);
    }

    void autocompleteFallsBackToLabels()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return FakeResponse::json(200, booruFixture("rule34.xxx/autocomplete.json"));
        });
        addBooru(tb, server, "safebooru.org");
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into source_tags (source, name, category, count, fetched_at) "
                           "values ('safebooru.org', 'landscape', 'general', 1, 1), "
                           "('gelbooru', 'landscape', 'copyright', 1, 1), "
                           "('gelbooru', 'landscape_format', 'metadata', 1, 1)"));
        });
        const Result r = tb.run(&SourceService::autocompleteOn, QString("safebooru.org"),
                                QString("land"));
        QVERIFY2(r.ok, qPrintable(r.message));
        const QJsonArray s = r.data.toObject().value("suggestions").toArray();
        QCOMPARE(s.size(), 3);
        const auto row = [&](int i) {
            const QJsonObject o = s.at(i).toObject();
            return std::make_tuple(o.value("name").toString(), o.value("category").toString(),
                                   o.value("count").toInteger());
        };
        QCOMPARE(row(0), std::make_tuple(QString("landscape"), QString("general"), qint64(4429)));
        QCOMPARE(row(1), std::make_tuple(QString("landscape_format"), QString("metadata"), qint64(291)));
        QCOMPARE(row(2), std::make_tuple(QString("landscape_background"), QString("unknown"), qint64(256)));
        QCOMPARE(server.requests().first().target, QByteArray("/autocomplete.php?q=land"));
    }

    void dateBoundsKeepBoorusApart()
    {
        // Two synthetic universes: on Gelbooru id n was created at base + n * 40 s, on
        // safebooru.org at base + n * 90 s (ids 1..60000 on both).
        const qint64 base = QDateTime(QDate(2026, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const qint64 maxId = 60000;
        const auto createdAt = [&](qint64 id, qint64 step) {
            const QDateTime t = QDateTime::fromMSecsSinceEpoch(base + id * step, QTimeZone::UTC);
            return QLocale::c().toString(t, "ddd MMM d HH:mm:ss") + " +0000 " +
                   QString::number(t.date().year());
        };
        const auto ids = [&](const FakeRequest &req) {
            const QUrlQuery q = queryOf(req);
            const QString tags = q.queryItemValue("tags", QUrl::FullyDecoded);
            QList<qint64> out;
            if (tags == "sort:id:desc") {
                out << maxId;
            } else {
                const qint64 min = tags.split(' ').first().mid(5).toLongLong();
                for (qint64 id = min; id < min + q.queryItemValue("limit").toInt() && id <= maxId; ++id)
                    out << id;
            }
            return out;
        };
        FakeHttpServer gel([&](const FakeRequest &req) {
            QJsonArray out;
            for (const qint64 id : ids(req))
                out.append(QJsonObject{{"id", id}, {"created_at", createdAt(id, 40000)}, {"tags", "x"}});
            return FakeResponse::json(
                200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", maxId}}},
                                               {"post", out}}).toJson());
        });
        FakeHttpServer safe([&](const FakeRequest &req) {
            QByteArray out = "<posts count=\"60000\" offset=\"0\">";
            for (const qint64 id : ids(req))
                out += QStringLiteral("<post id=\"%1\" tags=\"x\" created_at=\"%2\"/>")
                           .arg(id)
                           .arg(createdAt(id, 90000))
                           .toUtf8();
            return xmlResponse(out + "</posts>");
        });
        TestBackend tb;
        attach(tb, gel);
        addBooru(tb, safe, "safebooru.org");
        const auto expectedId = [&](const QString &day, qint64 step) {
            const qint64 instant =
                QDateTime(QDate::fromString(day, Qt::ISODate), QTime(0, 0), QTimeZone::UTC)
                    .toMSecsSinceEpoch();
            return qint64(std::ceil(double(instant - base) / double(step)));
        };
        const auto boundOn = [&](const QString &booru) {
            return tb.run(&SourceService::dateBoundsOn, booru, QString("2026-01-10"), QString(),
                          QString("UTC"));
        };
        Result r = boundOn("safebooru.org");
        QVERIFY2(r.ok, qPrintable(r.code + r.message));
        QCOMPARE(r.data.toObject().value("fromId").toInteger(), expectedId("2026-01-10", 90000));
        const auto samples = [&](const QString &source) {
            int n = 0;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare("select count(*) from posted_id_samples where source = ?");
                q.addBindValue(source);
                if (q.exec() && q.next())
                    n = q.value(0).toInt();
            });
            return n;
        };
        QVERIFY(samples("safebooru.org") > 0);
        QCOMPARE(samples("gelbooru"), 0);
        QCOMPARE(gel.requests().size(), 0);

        // Gelbooru walks its own ids, untouched by what safebooru.org resolved.
        r = boundOn("gelbooru");
        QVERIFY2(r.ok, qPrintable(r.code + r.message));
        QCOMPARE(r.data.toObject().value("fromId").toInteger(), expectedId("2026-01-10", 40000));
        QVERIFY(gel.requests().size() > 0);
        QVERIFY(samples("gelbooru") > 0);
        // And safebooru.org answers again from its own state.
        const int before = safe.requests().size();
        QCOMPARE(boundOn("safebooru.org").data.toObject().value("fromId").toInteger(),
                 expectedId("2026-01-10", 90000));
        QCOMPARE(safe.requests().size(), before);
    }

    void failuresNameTheBooru()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse("<html><body>nope</body></html>");
        });
        addBooru(tb, server, "safebooru.org");
        const Result r = searchOn(tb, "safebooru.org", "a");
        QCOMPARE(r.code, QString("UPSTREAM_INVALID"));
        QCOMPARE(r.message, QString("Safebooru returned an unreadable response"));
        UpstreamResult u;
        u.reason = UpstreamResult::Reason::Unavailable;
        QCOMPARE(SourceService::failureFor(u).message, QString("Gelbooru could not be reached"));
    }

    // An item matched only by md5 (another booru's post of the same file) never takes this
    // page's preview URL into its snapshot; the item of exactly this post still does.
    void previewBackfillOnlyForThePostsOwnItem()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        addBooru(tb, server, "safebooru.org");
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                           "snapshot_id, source, remote_id, retention_state, md5) values "
                           "('other','h1',1,0,'snap-other','gelbooru','99','kept',"
                           "'44b684d3e13469bfcaefe087bf43983c'), "
                           "('own','h2',1,0,'snap-own','safebooru.org','7000093','kept',"
                           "'8e575b77892425359b42c23566568baa')"));
            QVERIFY(q.exec("insert into post_snapshots (id, item_id, snapshot, source, remote_id, "
                           "fetched_at) values "
                           "('snap-other','other','{\"remoteId\":\"99\"}','gelbooru','99',0), "
                           "('snap-own','own','{\"remoteId\":\"7000093\"}','safebooru.org',"
                           "'7000093',0)"));
        });
        const auto snapshot = [&](const QString &id) {
            QString out;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare("select snapshot from post_snapshots where id = ?");
                q.addBindValue(id);
                if (q.exec() && q.next())
                    out = q.value(0).toString();
            });
            return out;
        };
        const Result r = searchOn(tb, "safebooru.org", "");
        const QJsonArray posts = r.data.toObject().value("posts").toArray();
        QCOMPARE(posts.at(0).toObject().value("mediaRef").toString(), QString("i:other"));
        QCOMPARE(posts.at(1).toObject().value("mediaRef").toString(), QString("i:own"));
        QTRY_VERIFY(snapshot("snap-own").contains("previewUrl"));
        QCOMPARE(snapshot("snap-other"), QString("{\"remoteId\":\"99\"}"));
    }

    // G107: a post shown by the ref of another booru's item of the same file is saved with its own
    // URLs once that item is purged, never with the other booru's.
    void purgedItemOfAnotherBooruIsSavedFromThePost()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        addBooru(tb, server, "safebooru.org");
        const QString md5 = "44b684d3e13469bfcaefe087bf43983c"; // of safebooru.org:7000100
        tb.backend->postHashes().remember("99", md5);
        const Result saved = svc::addFavorite(
            svc::be(tb),
            QJsonObject{{"remoteId", "99"}, {"tags", QJsonArray{"a"}}, {"width", 10},
                        {"height", 10}, {"rating", "general"},
                        {"fileUrl", "https://img4.gelbooru.com/images/44/b6/" + md5 + ".jpg"}});
        QVERIFY2(saved.ok, qPrintable(saved.message));
        const QString item = saved.data.toObject().value("itemId").toString();

        const QJsonObject post = searchOn(tb, "safebooru.org", "")
                                     .data.toObject().value("posts").toArray().first().toObject();
        QCOMPARE(post.value("mediaRef").toString(), "i:" + item);
        QJsonObject body = panbooru::app::library::favoriteBody(post.toVariantMap());
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QStringList paths;
            panbooru::backend::library::removeMemberships(db, {{item, "favorite", {}}}, 1000, &paths);
            panbooru::backend::library::expireRemovals(db, 1000 + 60'000);
        });
        // A booru whose post of the file was never shown has no URL to save from.
        QJsonObject unknown = body;
        unknown["remoteId"] = "tbib.org:5";
        QCOMPARE(svc::addFavorite(svc::be(tb), unknown).code, QString("BAD_REQUEST"));

        const Result again = svc::addFavorite(svc::be(tb), body);
        QVERIFY2(again.ok, qPrintable(again.message));
        QJsonObject snapshot;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (q.exec("select snapshot from post_snapshots") && q.next())
                snapshot = QJsonDocument::fromJson(q.value(0).toByteArray()).object();
        });
        QCOMPARE(snapshot.value("source").toString(), QString("safebooru.org"));
        QCOMPARE(snapshot.value("remoteId").toString(), QString("7000100"));
        for (const char *key : {"fileUrl", "previewUrl"}) {
            const QString host = QUrl(snapshot.value(QLatin1String(key)).toString()).host();
            QVERIFY2(host.endsWith("safebooru.org"), qPrintable(key + (": " + host)));
        }
    }

    // `tagOn` wants the booru's own word: Gelbooru's category, also once stored for this booru
    // with an unknown count, is none.
    void tagOnAsksTheBooruItself()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &req) {
            if (queryOf(req).queryItemValue("name") == "b")
                return xmlResponse(xmlTags({{"b", 4, 12}}));
            return xmlResponse(xmlTags({{"unrelated", 0, 99}}));
        });
        addBooru(tb, server, "safebooru.org");
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert into source_tags (source, name, category, count, fetched_at) values "
                      "('gelbooru', 'a', 'artist', 5, ?), ('gelbooru', 'b', 'artist', 5, ?)");
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            QVERIFY(q.exec());
        });
        // Stores both with Gelbooru's category and count -1.
        QVERIFY(tb.run(&SourceService::tagsOn, QString("safebooru.org"), QStringList{"a", "b"}).ok);
        QCOMPARE(server.requests().size(), 0);

        auto *source = tb.svc<SourceService>();
        const auto ask = [&](const QString &name) {
            std::optional<std::pair<bool, std::optional<gelbooru::Tag>>> out;
            source->tagOn("safebooru.org", name, nullptr,
                          [&](bool ok, const std::optional<gelbooru::Tag> &t) { out = {ok, t}; });
            if (!QTest::qWaitFor([&] { return out.has_value(); }, 5000))
                qFatal("tagOn never answered");
            return *out;
        };
        for (int round = 0; round < 2; ++round) { // the second from the stored rows
            const auto [missOk, miss] = ask("a");
            QVERIFY(missOk);
            QVERIFY(!miss);
            const auto [ok, tag] = ask("b");
            QVERIFY(ok && tag);
            QCOMPARE(tag->category, QString("character"));
            QCOMPARE(tag->count, 12);
            QCOMPARE(server.requests().size(), 2);
        }
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QVERIFY(QSqlQuery(db).exec("update source_tags set fetched_at = 1"));
        });
        ask("b");
        QCOMPARE(server.requests().size(), 3);
    }

    void tagOnFailureStoresNothing()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.status = 404;
            return r;
        });
        addBooru(tb, server, "safebooru.org");
        std::optional<bool> answer;
        tb.svc<SourceService>()->tagOn("safebooru.org", "a", nullptr,
                                       [&](bool ok, const std::optional<gelbooru::Tag> &) { answer = ok; });
        QTRY_VERIFY(answer);
        QVERIFY(!*answer);
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select count(*) from source_tags") && q.next());
            QCOMPARE(q.value(0).toInt(), 0);
        });
    }

    void tagCandidatesMostPostsFirst()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &req) {
            if (req.target.startsWith("/autocomplete.php"))
                return FakeResponse::json(200, R"j([{"label":"a_b (3)","value":"a_b"},)j"
                                               R"j({"label":"a_c (9)","value":"a_c"},)j"
                                               R"j({"label":"a_d","value":"a_d"}])j");
            return FakeResponse::json(200, R"j({"tag":[{"name":"a_x","type":0,"count":2},)j"
                                           R"j({"name":"a_y","type":0,"count":5}]})j");
        });
        attach(tb, server);
        addBooru(tb, server, "safebooru.org");
        const auto ask = [&](const QString &booru) {
            std::optional<QStringList> out;
            tb.svc<SourceService>()->tagCandidatesOn(
                booru, "a_", nullptr, [&](bool ok, const QStringList &names, bool complete) {
                    QVERIFY(ok && complete);
                    out = names;
                });
            if (!QTest::qWaitFor([&] { return out.has_value(); }, 5000))
                qFatal("never answered");
            return out.value_or(QStringList());
        };
        QCOMPARE(ask("safebooru.org"), (QStringList{"a_c", "a_b", "a_d"}));
        QCOMPARE(server.requests().last().target, QByteArray("/autocomplete.php?q=a_"));
        QCOMPARE(ask("gelbooru"), (QStringList{"a_y", "a_x"}));
        const QUrlQuery sent = queryOf(server.requests().last());
        QCOMPARE(sent.queryItemValue("name_pattern", QUrl::FullyDecoded), QString("a\\_%"));
        QCOMPARE(sent.queryItemValue("limit"), QString("20"));
    }

    void tagLookupsAreShared()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r = xmlResponse(xmlTags({{"b", 4, 12}}));
            r.delayMs = 200;
            return r;
        });
        addBooru(tb, server, "safebooru.org");
        auto *source = tb.svc<SourceService>();
        QList<Result> results;
        for (int i = 0; i < 2; ++i)
            source->tagsOn("safebooru.org", {"b"}, Reply([&](const Result &r) { results << r; }));
        QTRY_COMPARE(results.size(), 2);
        for (const Result &r : results)
            QCOMPARE(r.data.toObject().value("tags").toArray().size(), 1);
        QCOMPARE(server.requests().size(), 1);
    }

    void goneCallersAskNothing()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r = xmlResponse(xmlTags({}));
            r.delayMs = 300;
            return r;
        });
        addBooru(tb, server, "safebooru.org");
        auto *source = tb.svc<SourceService>();
        bool busyDone = false;
        source->tagsOn("safebooru.org", {"h0", "h1", "h2", "h3"},
                       Reply([&](const Result &) { busyDone = true; }));
        auto *caller = new QObject;
        bool called = false;
        source->lookupTagsOn("safebooru.org", {"x"}, caller,
                             [&](SourceService::TagsResult) { called = true; });
        waitForReads(*tb.backend); // "x" waits behind the four out
        QTRY_COMPARE(server.requests().size(), 4);
        delete caller;
        QTRY_VERIFY(busyDone);
        QTest::qWait(100);
        QCOMPARE(server.requests().size(), 4);
        QVERIFY(!called);
    }

    void tagLookupsAreCapped()
    {
        const auto unknownTags = [](const Result &r) {
            int n = 0;
            for (const QJsonValue &t : r.data.toObject().value("tags").toArray())
                if (t.toObject().value("category") == "unknown" && t.toObject().value("count").isNull())
                    ++n;
            return n;
        };
        const auto rows = [](TestBackend &tb) {
            int n = 0;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                if (q.exec("select count(*) from source_tags where source = 'safebooru.org'") && q.next())
                    n = q.value(0).toInt();
            });
            return n;
        };
        const auto namesFrom = [](const QString &prefix, int from, int n) {
            QStringList out;
            for (int i = from; i < from + n; ++i)
                out << prefix + QString::number(i);
            return out;
        };
        {
            // 100 names per call: the others are unknown and not stored.
            TestBackend tb;
            FakeHttpServer server([](const FakeRequest &) { return xmlResponse(xmlTags({})); });
            addBooru(tb, server, "safebooru.org");
            const Result r = tb.run(&SourceService::tagsOn, QString("safebooru.org"), namesFrom("n", 0, 105));
            QVERIFY2(r.ok, qPrintable(r.message));
            QCOMPARE(server.requests().size(), 100);
            QCOMPARE(unknownTags(r), 5);
            QCOMPARE(rows(tb), 100); // the misses asked for
            // Asked again, the five go out.
            tb.run(&SourceService::tagsOn, QString("safebooru.org"), namesFrom("n", 0, 105));
            QCOMPARE(server.requests().size(), 105);
        }
        {
            // 400 waiting per booru.
            TestBackend tb;
            FakeHttpServer server([](const FakeRequest &) {
                FakeResponse r;
                r.hang = true;
                return r;
            });
            addBooru(tb, server, "safebooru.org");
            auto *source = tb.svc<SourceService>();
            for (int i = 0; i < 4; ++i)
                source->tagsOn("safebooru.org", namesFrom("q", i * 100, 100), Reply([](const Result &) {}));
            source->tagsOn("safebooru.org", namesFrom("r", 0, 4), Reply([](const Result &) {}));
            QTRY_COMPARE(server.requests().size(), 4);
            QTest::qWait(200);
            QCOMPARE(server.requests().size(), 4); // 4 out, 400 waiting
            const Result r = tb.run(&SourceService::tagsOn, QString("safebooru.org"), namesFrom("s", 0, 3));
            QVERIFY2(r.ok, qPrintable(r.message));
            QCOMPARE(unknownTags(r), 3);
            QCOMPARE(rows(tb), 0);
            QCOMPARE(server.requests().size(), 4);
        }
    }

    void droppedBooruDrainsItsWork()
    {
        TestBackend tb;
        const qint64 base = QDateTime(QDate(2026, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        FakeHttpServer server([&](const FakeRequest &req) {
            FakeResponse r;
            if (queryOf(req).queryItemValue("s") == "tag") {
                r = xmlResponse(xmlTags({}));
            } else {
                const QDateTime t = QDateTime::fromMSecsSinceEpoch(base + qint64(60000) * 90000, QTimeZone::UTC);
                const QString at = QLocale::c().toString(t, "ddd MMM d HH:mm:ss") + " +0000 " +
                                   QString::number(t.date().year());
                r = xmlResponse(QStringLiteral("<posts count=\"60000\"><post id=\"60000\" tags=\"x\" "
                                               "created_at=\"%1\"/></posts>").arg(at).toUtf8());
            }
            r.delayMs = 300;
            return r;
        });
        addBooru(tb, server, "safebooru.org");
        auto *source = tb.svc<SourceService>();
        QStringList names;
        for (int i = 0; i < 10; ++i)
            names << QStringLiteral("t%1").arg(i);
        std::optional<Result> tags, dates;
        source->tagsOn("safebooru.org", names, Reply([&](const Result &r) { tags = r; }));
        source->dateBoundsOn("safebooru.org", "2026-01-10", {}, "UTC",
                             Reply([&](const Result &r) { dates = r; }));
        QTRY_COMPARE(server.requests().size(), 5); // 4 tag lookups and the walk's first step
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        QTRY_VERIFY(tags && dates);
        QCOMPARE(dates->code, QString("BOORU_UNAVAILABLE"));
        QTest::qWait(100);
        QCOMPARE(server.requests().size(), 5); // nothing queued went out
    }

    void clientNeedsTheRequiredKey()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) { return xmlResponse("<notes/>"); });
        addBooru(tb, server, "rule34.xxx");
        auto *source = tb.svc<SourceService>();
        QVERIFY(!source->clientFor("rule34.xxx"));
        const auto notes = svc::notes(svc::be(tb), QJsonObject{{"id", "rule34.xxx:5"}, {"hasNotes", true}});
        QVERIFY2(notes.ok, qPrintable(notes.message));
        QVERIFY(notes.data.toObject().value("notes").toArray().isEmpty());
        QCOMPARE(server.requests().size(), 0);
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").userId, "7"));
        QVERIFY(tb.backend->secrets().set(secretKeys("rule34.xxx").apiKey, "KEY7"));
        QVERIFY(source->clientFor("rule34.xxx"));
    }

    void dateWalkTagsAreTranslated()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse("<posts count=\"0\"></posts>");
        });
        addBooru(tb, server, "safebooru.org");
        const auto r = tb.run(&SourceService::dateBoundsOn, QString("safebooru.org"),
                              QString("2026-01-10"), QString(), QString("UTC"));
        QVERIFY(!server.requests().isEmpty());
        const auto profile = knownBooru("safebooru.org");
        for (const FakeRequest &req : server.requests()) {
            const QString sent = tagsSent(req);
            QCOMPARE(panbooru::core::translateQuery(sent, profile), std::optional<QString>(sent));
        }
        Q_UNUSED(r);
    }

    void ratingsAreNormalized()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            return xmlResponse(xmlPosts(
                2, {xmlPost("safebooru.org", 1, "s", "sky", "00000000000000000000000000000001"),
                    xmlPost("safebooru.org", 2, "general", "sky", "00000000000000000000000000000002")}));
        });
        addBooru(tb, server, "safebooru.org");
        const Result r = searchOn(tb, "safebooru.org", "sky", {"General"});
        QCOMPARE(postIds(r), QStringList{"safebooru.org:2"});
        QCOMPARE(tagsSent(server.requests().last()), QString("sky rating:general"));
        QVERIFY(tb.run(&SourceService::countOn, QString("safebooru.org"), QString("sky"),
                       QStringList{"General"}).ok);
        QCOMPARE(tagsSent(server.requests().last()), QString("sky rating:general"));
    }

    // A booru that can't be asked still serves its cache to the backend (file-name templates,
    // the library tag refresh); only the QML-facing `tagsOn` says it is unavailable.
    void unusableBoorusServeTheirCache()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) { return xmlResponse(xmlTags({})); });
        attach(tb, server);
        addBooru(tb, server, "safebooru.org");
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("insert into source_tags (source, name, category, count, fetched_at) "
                           "values ('gelbooru', 'a', 'artist', 5, 1), "
                           "('safebooru.org', 'b', 'character', 7, 1), "
                           "('safebooru.org', 'gone', '', 0, 1)"));
        });
        auto *source = tb.svc<SourceService>();
        const auto lookup = [&](const QString &booru, const QStringList &names) {
            std::optional<SourceService::TagsResult> out;
            source->lookupTagsOn(booru, names, nullptr,
                                 [&](SourceService::TagsResult r) { out = r; });
            if (!QTest::qWaitFor([&] { return out.has_value(); }, 5000))
                qFatal("lookup never answered");
            QStringList rows;
            for (const gelbooru::Tag &t : out->tags)
                rows << QStringLiteral("%1 %2 %3").arg(t.name, t.category).arg(t.count);
            return std::make_pair(*out, rows);
        };
        const auto rows = [&]() {
            int n = 0;
            tb.backend->db().runBlocking([&](QSqlDatabase &db) {
                QSqlQuery q(db);
                if (q.exec("select count(*) from source_tags") && q.next())
                    n = q.value(0).toInt();
            });
            return n;
        };
        const auto run = [&](auto method, auto... args) { return tb.run(method, args...); };
        QVERIFY(run(&BooruRegistry::setDefault, QString("safebooru.org")).ok);
        QVERIFY(run(&BooruRegistry::setEnabled, QString("gelbooru"), false).ok);

        // Gelbooru switched off: its stale row, the rest unknown, nothing asked or stored.
        auto [gel, gelRows] = lookup("gelbooru", {"a", "z"});
        QVERIFY(gel.ok);
        QVERIFY(gel.unavailable);
        QCOMPARE(gelRows, (QStringList{"a artist 5", "z unknown -1"}));
        QCOMPARE(run(&SourceService::tagsOn, QString("gelbooru"), QStringList{"a"}).code,
                 QString("BOORU_UNAVAILABLE"));

        // Another booru switched off: its rows, Gelbooru's category, unknown; a cached miss
        // stays out.
        QVERIFY(run(&BooruRegistry::setEnabled, QString("gelbooru"), true).ok);
        QVERIFY(run(&BooruRegistry::setDefault, QString("gelbooru")).ok);
        QVERIFY(run(&BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        auto [other, otherRows] = lookup("safebooru.org", {"b", "a", "gone", "z"});
        QVERIFY(other.ok);
        QVERIFY(other.unavailable);
        QCOMPARE(otherRows, (QStringList{"b character 7", "a artist -1", "z unknown -1"}));
        QCOMPARE(run(&SourceService::tagsOn, QString("safebooru.org"), QStringList{"b"}).code,
                 QString("BOORU_UNAVAILABLE"));

        QCOMPARE(server.requests().size(), 0);
        QCOMPARE(rows(), 3);
    }

    // Without a fetcher a request answers at once, inside the lookup's own loop: the caller
    // still gets exactly one answer.
    void synchronousAnswersFinishOnce()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) { return xmlResponse(xmlTags({})); });
        addBooru(tb, server, "safebooru.org");
        tb.backend->setFetcher(nullptr);
        int answers = 0;
        Result last;
        tb.svc<SourceService>()->tagsOn("safebooru.org", {"a", "b"}, Reply([&](const Result &r) {
            ++answers;
            last = r;
        }));
        QTRY_COMPARE(answers, 1);
        QTest::qWait(100);
        QCOMPARE(answers, 1);
        QCOMPARE(last.code, QString("UPSTREAM_UNAVAILABLE"));
    }

    // A wanted name queued behind one whose callers are all gone still goes out and answers.
    void wantedLookupsPassGoneOnes()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &req) {
            const QString name = queryOf(req).queryItemValue("name");
            FakeResponse r = xmlResponse(xmlTags({{name, 4, 3}}));
            r.delayMs = name.startsWith('h') ? 1000 : 0;
            return r;
        });
        addBooru(tb, server, "safebooru.org");
        auto *source = tb.svc<SourceService>();
        bool busyDone = false;
        source->tagsOn("safebooru.org", {"h0", "h1", "h2", "h3"},
                       Reply([&](const Result &) { busyDone = true; }));
        auto *caller = new QObject;
        source->lookupTagsOn("safebooru.org", {"dead"}, caller, [](SourceService::TagsResult) {});
        waitForReads(*tb.backend);
        std::optional<Result> wanted;
        source->tagsOn("safebooru.org", {"wanted"}, Reply([&](const Result &r) { wanted = r; }));
        waitForReads(*tb.backend); // "dead" then "wanted" wait behind the four out
        QTRY_COMPARE(server.requests().size(), 4);
        QTest::qWait(50);
        QCOMPARE(server.requests().size(), 4);
        delete caller;
        QTRY_VERIFY(busyDone && wanted);
        const QJsonArray tags = wanted->data.toObject().value("tags").toArray();
        QCOMPARE(tags.size(), 1);
        QCOMPARE(tags.first().toObject().value("name").toString(), QString("wanted"));
        QStringList asked;
        for (const FakeRequest &req : server.requests())
            asked << queryOf(req).queryItemValue("name");
        QVERIFY(asked.contains("wanted"));
        QVERIFY(!asked.contains("dead"));
    }

    void droppedBooruStillAnswers()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &req) {
            if (queryOf(req).queryItemValue("s") == "tag")
                return xmlResponse(xmlTags({}));
            return xmlResponse(booruFixture("safebooru.org/posts.xml"));
        });
        addBooru(tb, server, "safebooru.org");
        auto *source = tb.svc<SourceService>();
        auto *registry = tb.svc<BooruRegistry>();
        QStringList names;
        for (int i = 0; i < 10; ++i)
            names << QStringLiteral("t%1").arg(i);
        int answers = 0;
        source->searchOn("safebooru.org", "a", {}, 0, std::nullopt,
                         Reply([&](const Result &) { ++answers; }));
        source->tagsOn("safebooru.org", names, Reply([&](const Result &) { ++answers; }));
        source->dateBoundsOn("safebooru.org", "2026-01-10", {}, "UTC",
                             Reply([&](const Result &) { ++answers; }));
        registry->remove("safebooru.org", Reply([](const Result &) {}));
        QTRY_COMPARE(answers, 3);
        QVERIFY(!source->clientFor("safebooru.org"));
    }
};

QTEST_MAIN(TstSource)
#include "tst_source.moc"
