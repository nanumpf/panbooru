// "Find on Gelbooru": the steps of a lookup and every outcome of the design's table, against a
// local Gelbooru and a local SauceNAO. What counts most is when nothing is sent to SauceNAO.

#include "backend/lookup/imagelookupservice.h"
#include "backend/log.h"
#include "backend/media/mediaref.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/sourceservice.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"

#include <QBuffer>
#include <QSignalSpy>
#include <QUrlQuery>
#include <QtTest>

using namespace panbooru::backend;
using State = ImageLookupService::State;

namespace
{
const QString kKey = QStringLiteral("sauce-key-0123456789");
const QString kFileName = QStringLiteral("holiday-secret-name.png");

QStringList g_log;
QtMessageHandler g_previous = nullptr;
void keepLog(QtMsgType, const QMessageLogContext &, const QString &message)
{
    g_log << redact(message); // as the app's handler prints it
}

QByteArray png(QRgb color, QSize size = {60, 40})
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    image.setText("Comment", "taken-at-home");
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "png"))
        qFatal("encode failed");
    return out;
}

QString md5(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex();
}

struct Post {
    int id = 0;
    QString md5;
    QString rating = "general";
    QString status = "active";
};

QByteArray sauce(const QList<QPair<double, int>> &results, double minimum = 40, int left = 61)
{
    QJsonArray list;
    for (const auto &[similarity, id] : results)
        list.append(QJsonObject{
            {"header", QJsonObject{{"similarity", QString::number(similarity)}}},
            {"data", QJsonObject{{"gelbooru_id", id}}}});
    return QJsonDocument(QJsonObject{{"header", QJsonObject{{"status", 0},
                                                            {"minimum_similarity", minimum},
                                                            {"short_remaining", 3},
                                                            {"long_remaining", left}}},
                                     {"results", list}})
        .toJson();
}

struct Fixture {
    TestBackend tb;
    QTemporaryDir files;
    QList<Post> posts;
    int gelbooruStatus = 200;
    QByteArray gelbooruBody; ///< instead of the posts
    int failIdsWith = 0;     ///< HTTP status of requests by id
    FakeResponse sauceAnswer = FakeResponse::json(200, sauce({}));
    FakeHttpServer gelbooru;
    FakeHttpServer saucenao;
    ImageLookupService *lookup = nullptr;
    QStringList found;

    Fixture()
        : gelbooru([this](const FakeRequest &r) { return answer(r); }),
          saucenao([this](const FakeRequest &) { return sauceAnswer; })
    {
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(gelbooru.baseUrl()));
        f->setTestHostOverride("saucenao.com", QUrl(saucenao.baseUrl()));
        f->setBackoff(1, 1);
        lookup = tb.svc<ImageLookupService>();
        QObject::connect(lookup, &ImageLookupService::found, lookup,
                         [this](const QString &key) { found << key; });
    }

    FakeResponse answer(const FakeRequest &r) const
    {
        const QUrlQuery q(QUrl(QString::fromUtf8(r.target)).query());
        const QString id = q.queryItemValue("id");
        if (!id.isEmpty() && failIdsWith)
            return FakeResponse::json(failIdsWith, "{}");
        if (gelbooruStatus != 200)
            return FakeResponse::json(gelbooruStatus, "{}");
        if (!gelbooruBody.isEmpty())
            return FakeResponse::json(200, gelbooruBody);
        const QString tags = q.queryItemValue("tags", QUrl::FullyDecoded);
        QJsonArray out;
        for (const Post &p : posts)
            if (id.isEmpty() ? tags == "md5:" + p.md5 : id.toInt() == p.id)
                out.append(QJsonObject{
                    {"id", p.id},
                    {"md5", p.md5},
                    {"rating", p.rating},
                    {"status", p.status},
                    {"width", 100},
                    {"height", 50},
                    {"tags", "cat"},
                    {"file_url", "https://img3.gelbooru.com/images/aa/bb/" + p.md5 + ".png"}});
        QJsonObject root{{"@attributes", QJsonObject{{"limit", 1}, {"count", out.size()}}}};
        if (!out.isEmpty())
            root.insert("post", out);
        return FakeResponse::json(200, QJsonDocument(root).toJson());
    }

    void saveKey(const QString &key = kKey)
    {
        const Result r =
            awaitReply([&](Reply reply) { lookup->saveKey(key, std::move(reply)); });
        if (!r.ok)
            qFatal("saveKey failed");
    }
    QString file(const QByteArray &bytes, const QString &name = kFileName)
    {
        const QString path = files.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size())
            qFatal("cannot write");
        return path;
    }
    State state() const { return lookup->status().state; }
    bool settle()
    {
        return QTest::qWaitFor([&] { return !lookup->running(); }, 10000);
    }
    int asked() const { return int(gelbooru.requests().size()); }
    int sent() const { return int(saucenao.requests().size()); }
};
} // namespace

#define SETTLED(state_)                                                                            \
    do {                                                                                           \
        QVERIFY(f.settle());                                                                       \
        QCOMPARE(int(f.state()), int(state_));                                                     \
    } while (0)

class TstImageLookup : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        g_log.clear();
        g_previous = qInstallMessageHandler(keepLog);
    }
    void cleanup()
    {
        qInstallMessageHandler(g_previous);
        const QString log = g_log.join('\n');
        for (const QString &secret : {kKey, kFileName, QStringLiteral("minimum_similarity"),
                                      md5(png(qRgb(200, 0, 0)))})
            QVERIFY2(!log.contains(secret, Qt::CaseInsensitive), qPrintable(secret));
    }

    // ---- the exact file ----

    void theExactFileOpensAndNothingIsSent()
    {
        Fixture f;
        f.saveKey();
        const QByteArray bytes = png(qRgb(200, 0, 0));
        f.posts = {{77, md5(bytes)}};
        f.lookup->lookUpFile(f.file(bytes));
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"77"});
        QCOMPARE(f.sent(), 0);
    }

    void aHiddenExactMatchIsAPlainMissAndNothingIsSent()
    {
        Fixture f;
        f.saveKey();
        f.tb.backend->setSafeMode(true);
        const QByteArray bytes = png(qRgb(200, 0, 0));
        f.posts = {{77, md5(bytes), "explicit"}};
        f.lookup->lookUpFile(f.file(bytes));
        SETTLED(State::NoMatch);
        QVERIFY(f.found.isEmpty());
        QVERIFY(f.lookup->status().message.isEmpty());
        QCOMPARE(f.sent(), 0);
        // A General one opens there too.
        f.posts.first().rating = "general";
        f.lookup->lookUpFile(f.file(bytes));
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"77"});
    }

    /// Whatever a miss says for this file and key, a hidden match says too.
    void aHiddenExactMatchEndsLikeAMiss_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("key");
        QTest::addColumn<int>("state");
        const QByteArray image = png(qRgb(200, 0, 0));
        QTest::newRow("key") << image << kFileName << true << int(State::NoMatch);
        QTest::newRow("no key") << image << kFileName << false << int(State::NoKey);
        QTest::newRow("video") << QByteArray("\x1A\x45\xDF\xA3webm", 8) << "a.webm" << true
                               << int(State::NoMatchVideo);
        QTest::newRow("too large") << png(qRgb(0, 0, 0), {4200, 4100}) << kFileName << true
                                   << int(State::TooLarge);
    }
    void aHiddenExactMatchEndsLikeAMiss()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QString, name);
        QFETCH(bool, key);
        QFETCH(int, state);
        Fixture f;
        if (key)
            f.saveKey();
        f.tb.backend->setSafeMode(true);
        const QString path = f.file(bytes, name);
        f.lookup->lookUpFile(path);
        SETTLED(state);
        const auto miss = f.lookup->status();
        const int sent = f.sent();
        f.posts = {{77, md5(bytes), "explicit"}};
        f.lookup->lookUpFile(path);
        SETTLED(state);
        const auto hidden = f.lookup->status();
        QCOMPARE(hidden.exactChecked, miss.exactChecked);
        QCOMPARE(hidden.video, miss.video);
        QCOMPARE(hidden.message, miss.message);
        QCOMPARE(hidden.picture, miss.picture);
        QVERIFY(f.found.isEmpty());
        QCOMPARE(f.sent(), sent); // the image stays here
        if (!key) { // also once a key is there
            f.saveKey();
            f.lookup->retry();
            SETTLED(State::NoMatch);
            QCOMPARE(f.sent(), sent);
        }
    }

    void aDeletedExactMatchIsAMissAndNothingIsSent()
    {
        Fixture f;
        f.saveKey();
        const QByteArray bytes = png(qRgb(200, 0, 0));
        f.posts = {{77, md5(bytes), "general", "deleted"}};
        f.lookup->lookUpFile(f.file(bytes));
        SETTLED(State::NoMatch);
        QCOMPARE(f.sent(), 0);
    }

    void aFailedCheckStopsAndNothingIsSent_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("rate limit") << 429 << QByteArray();
        QTest::newRow("server error") << 503 << QByteArray();
        QTest::newRow("refused") << 401 << QByteArray();
        QTest::newRow("html") << 200 << QByteArray("<html>busy</html>");
        QTest::newRow("no list") << 200 << QByteArray("{}");
        QTest::newRow("array") << 200 << QByteArray("[]");
        QTest::newRow("message") << 200 << QByteArray(R"({"success":false,"message":"down"})");
        QTest::newRow("count without posts") << 200 << QByteArray(R"({"@attributes":{"count":4}})");
        // Doesn't say that Gelbooru doesn't have the file.
        QTest::newRow("no count") << 200 << QByteArray(R"({"@attributes":{"limit":1}})");
        QTest::newRow("another post")
            << 200
            << QByteArray(R"({"@attributes":{"count":9},"post":[{"id":5,"md5":"00"}]})");
    }
    void aFailedCheckStopsAndNothingIsSent()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        Fixture f;
        f.saveKey();
        f.gelbooruStatus = status;
        f.gelbooruBody = body;
        const QByteArray bytes = png(qRgb(200, 0, 0));
        f.lookup->lookUpFile(f.file(bytes));
        SETTLED(State::Failed);
        QVERIFY(f.lookup->status().message.contains("Gelbooru"));
        QCOMPARE(f.sent(), 0);
        QVERIFY(f.found.isEmpty());
        // Retry goes on from there.
        QTest::qWait(20);
        f.gelbooruStatus = 200;
        f.gelbooruBody.clear();
        f.posts = {{77, md5(bytes)}};
        f.lookup->retry();
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"77"});
    }

    void unreachableGelbooru()
    {
        Fixture f;
        f.saveKey();
        f.gelbooru.close();
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::Failed);
        QCOMPARE(f.lookup->status().message, "Gelbooru can't be reached");
        QCOMPARE(f.sent(), 0);
    }

    // ---- files ----

    void whatIsNoImageAsksNobody()
    {
        Fixture f;
        f.saveKey();
        for (const QString &path :
             {f.file("words", "a.png"), f.file("", "b.png"), f.files.path(), QString("/none/x.png")}) {
            f.lookup->lookUpFile(path);
            SETTLED(State::Unreadable);
        }
        QCOMPARE(f.asked() + f.sent(), 0);
    }

    void aVideoIsFoundOnlyByItsFile()
    {
        Fixture f;
        f.saveKey();
        const QByteArray mp4 = QByteArray("\0\0\0\x18" "ftypmp42\0\0\0\0mp42isom", 24) + "data";
        f.lookup->lookUpFile(f.file(mp4, "clip.mp4"));
        SETTLED(State::NoMatchVideo);
        QVERIFY(f.lookup->status().video);
        QCOMPARE(f.sent(), 0);
        f.posts = {{78, md5(mp4)}};
        f.lookup->lookUpFile(f.file(mp4, "clip.mp4"));
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"78"});
    }

    void aTooLargeImageIsOnlyAskedForByItsHash()
    {
        Fixture f;
        f.saveKey();
        f.lookup->lookUpFile(f.file(png(qRgb(0, 0, 0), {4200, 4100})));
        SETTLED(State::TooLarge);
        QCOMPARE(f.asked(), 1);
        QCOMPARE(f.sent(), 0);
    }

    // ---- the key ----

    void withoutAKeyNothingIsSent()
    {
        Fixture f;
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::NoKey);
        QVERIFY(f.lookup->status().exactChecked);
        QImage pasted(20, 20, QImage::Format_RGB32);
        pasted.fill(Qt::red);
        f.lookup->lookUpImage(pasted);
        SETTLED(State::NoKey);
        QVERIFY(!f.lookup->status().exactChecked);
        QCOMPARE(f.sent(), 0);
        QCOMPARE(f.asked(), 1); // no file, no hash
        // With one it carries on.
        f.saveKey();
        f.lookup->retry();
        SETTLED(State::NoMatch);
        QCOMPARE(f.sent(), 1);
    }

    void theKeyIsCheckedStoredAndRemoved()
    {
        Fixture f;
        QVERIFY(!f.lookup->keyStatus().saved);
        const Result bad = awaitReply([&](Reply r) { f.lookup->saveKey("a b", r); });
        QCOMPARE(bad.code, "BAD_REQUEST");
        QVERIFY(!bad.message.contains("a b"));
        f.saveKey("  " + kKey + "\n");
        QVERIFY(f.lookup->keyStatus().saved);
        QCOMPARE(f.tb.backend->secrets().get("saucenao.api_key"), kKey);
        QCOMPARE(f.sent(), 0); // not tried
        QVERIFY(awaitReply([&](Reply r) { f.lookup->removeKey(r); }).ok);
        QVERIFY(!f.lookup->keyStatus().saved);
    }

    // ---- SauceNAO ----

    void whatIsSent()
    {
        Fixture f;
        f.saveKey();
        const QByteArray bytes = png(qRgb(200, 0, 0), {2400, 1200});
        f.lookup->lookUpFile(f.file(bytes));
        SETTLED(State::NoMatch);
        QCOMPARE(f.lookup->keyStatus().searchesLeft, 61);
        QCOMPARE(f.sent(), 1);
        const FakeRequest r = f.saucenao.requests().first();
        QCOMPARE(r.target, "/search.php");
        QVERIFY(r.body.contains("name=\"api_key\"\r\n\r\n" + kKey.toLatin1() + "\r\n"));
        QVERIFY(!r.body.contains("holiday"));
        QVERIFY(!r.body.contains("taken-at-home"));
        QVERIFY(!r.body.contains(md5(bytes).toLatin1()));
        const qsizetype start = r.body.indexOf("\xff\xd8");
        const QImage image = QImage::fromData(r.body.mid(start), "jpg");
        QCOMPARE(image.size(), QSize(1000, 500));
        // The key and the hash go to nobody else.
        for (const FakeRequest &g : f.gelbooru.requests())
            QVERIFY(!g.target.contains(kKey.toLatin1()));
    }

    void oneStrongMatchOpens()
    {
        Fixture f;
        f.saveKey();
        f.posts = {{1, "a1"}, {2, "a2"}};
        f.sauceAnswer = FakeResponse::json(200, sauce({{92.4, 1}, {60, 2}}));
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"1"});
    }

    void otherwiseTheBestFourAreShown_data()
    {
        QTest::addColumn<QList<double>>("similarities");
        QTest::newRow("several strong") << QList<double>{95, 90, 60};
        QTest::newRow("only weaker") << QList<double>{84.9};
        QTest::newRow("many") << QList<double>{70, 69, 68, 67, 66, 65};
    }
    void otherwiseTheBestFourAreShown()
    {
        QFETCH(QList<double>, similarities);
        Fixture f;
        f.saveKey();
        QList<QPair<double, int>> results;
        for (int i = 0; i < similarities.size(); ++i) {
            f.posts.append({i + 1, "b" + QString::number(i)});
            results.prepend({similarities.at(i), i + 1});
        }
        f.sauceAnswer = FakeResponse::json(200, sauce(results));
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::Matches);
        QVERIFY(f.found.isEmpty());
        const auto matches = f.lookup->status().matches;
        QCOMPARE(matches.size(), std::min<qsizetype>(4, similarities.size()));
        for (int i = 0; i < matches.size(); ++i) {
            QCOMPARE(matches.at(i).similarity, similarities.at(i));
            QCOMPARE(matches.at(i).post.value("id").toString(), QString::number(i + 1));
        }
    }

    void missingAndDeletedPostsAreLeftOutFirst()
    {
        Fixture f;
        f.saveKey();
        // 1 is deleted and 3 unknown: the one strong match that remains opens.
        f.posts = {{1, "c1", "general", "deleted"}, {2, "c2"}};
        f.sauceAnswer = FakeResponse::json(200, sauce({{95, 1}, {90, 2}, {88, 3}}));
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"2"});
        f.posts.removeLast();
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::NoMatch);
    }

    void safeModeHidesMatchesWithoutAWord()
    {
        Fixture f;
        f.saveKey();
        f.tb.backend->setSafeMode(true);
        f.posts = {{1, "d1", "explicit"}, {2, "d2", "sensitive"}, {3, "d3"}};
        f.sauceAnswer = FakeResponse::json(200, sauce({{95, 1}, {60, 2}}));
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::NoMatch);
        QVERIFY(f.lookup->status().message.isEmpty());
        QVERIFY(f.lookup->status().matches.isEmpty());
        f.sauceAnswer = FakeResponse::json(200, sauce({{95, 1}, {60, 3}}));
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::Matches);
        QCOMPARE(f.lookup->status().matches.size(), 1);
    }

    void refusals_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<int>("expected");
        const auto message = [](int status, const QByteArray &text) {
            return QByteArray("{\"header\":{\"status\":" + QByteArray::number(status) +
                              ",\"message\":\"" + text + "\"}}");
        };
        QTest::newRow("key") << 403 << message(-1, "The anonymous account type does not permit "
                                                   "API usage.")
                             << int(State::KeyRefused);
        QTest::newRow("short") << 429 << message(-2, "Search Rate Too High.")
                               << int(State::ShortLimit);
        QTest::newRow("daily") << 429 << message(-2, "Daily Search Limit Exceeded.")
                               << int(State::DailyLimit);
        QTest::newRow("bot check") << 403 << QByteArray("<!DOCTYPE html>")
                                   << int(State::SauceNaoUnreachable);
        QTest::newRow("down") << 503 << QByteArray() << int(State::SauceNaoUnreachable);
    }
    void refusals()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(int, expected);
        Fixture f;
        f.saveKey();
        f.sauceAnswer = FakeResponse::json(status, body);
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(expected);
        QCOMPARE(f.sent(), 1); // no automatic retry
        if (State(expected) == State::ShortLimit)
            QCOMPARE(f.lookup->status().waitMs, 30'000);
        // Retry asks SauceNAO again, not Gelbooru.
        QTest::qWait(20);
        const int asked = f.asked();
        f.sauceAnswer = FakeResponse::json(200, sauce({}));
        f.lookup->retry();
        SETTLED(State::NoMatch);
        QCOMPARE(f.sent(), 2);
        QCOMPARE(f.asked(), asked);
    }

    void aRetryOfTheMatchesNeedsNoSecondSearch()
    {
        Fixture f;
        f.saveKey();
        f.posts = {{1, "e1"}};
        f.failIdsWith = 503;
        f.sauceAnswer = FakeResponse::json(200, sauce({{95, 1}}));
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::Failed);
        QTest::qWait(20);
        f.failIdsWith = 0;
        f.lookup->retry();
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"1"});
        QCOMPARE(f.sent(), 1);
    }

    // ---- ending and replacing ----

    void cancellingEndsItAtAnyStep()
    {
        Fixture f;
        f.saveKey();
        f.posts = {{1, "f1"}};
        f.sauceAnswer = FakeResponse::json(200, sauce({{95, 1}}));
        f.sauceAnswer.hold = true;
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        f.lookup->cancel(); // while the file is read
        QCOMPARE(int(f.state()), int(State::Idle));
        QTest::qWait(30);
        QCOMPARE(f.asked() + f.sent(), 0);

        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        QTRY_COMPARE(f.sent(), 1);
        f.lookup->cancel(); // while SauceNAO works
        f.saucenao.release();
        QTest::qWait(50);
        QCOMPARE(int(f.state()), int(State::Idle));
        QVERIFY(f.found.isEmpty());
        QVERIFY(f.lookup->status().picture.isNull());
        f.lookup->retry(); // nothing to repeat
        QCOMPARE(int(f.state()), int(State::Idle));
    }

    void aSecondLookupReplacesTheFirst()
    {
        Fixture f;
        f.saveKey();
        const QByteArray second = png(qRgb(0, 200, 0));
        f.posts = {{1, "f1"}, {9, md5(second)}};
        f.sauceAnswer = FakeResponse::json(200, sauce({{95, 1}}));
        f.sauceAnswer.hold = true;
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        QTRY_COMPARE(f.sent(), 1);
        f.lookup->lookUpFile(f.file(second, "second.png"));
        f.saucenao.release();
        SETTLED(State::Idle);
        QTest::qWait(30);
        QCOMPARE(f.found, QStringList{"9"});
    }

    void aChangeOfSafeModeEndsIt()
    {
        Fixture f;
        f.saveKey();
        f.posts = {{1, "g1", "explicit"}};
        f.sauceAnswer = FakeResponse::json(200, sauce({{60, 1}}));
        f.lookup->lookUpFile(f.file(png(qRgb(200, 0, 0))));
        SETTLED(State::Matches);
        f.tb.backend->setSafeMode(true);
        QTRY_COMPARE(int(f.state()), int(State::Idle));
        QVERIFY(f.lookup->status().matches.isEmpty());
    }

    // ---- a post of another booru ----

    void aPostUsesTheHashItsBooruGave()
    {
        Fixture f;
        f.posts = {{5, QString(32, 'a')}};
        f.lookup->lookUpPost({QString(32, 'A'), "r:" + QString(32, '0'), {}, false});
        SETTLED(State::Idle);
        QCOMPARE(f.found, QStringList{"5"});
    }

    void aPostWhosePictureCantBeLoaded()
    {
        Fixture f;
        f.saveKey();
        f.lookup->lookUpPost({QString(32, 'a'), "r:" + QString(32, '0'), {}, false});
        SETTLED(State::Failed);
        QCOMPARE(f.lookup->status().message, "The image couldn't be loaded");
        QCOMPARE(f.asked(), 1);
        QCOMPARE(f.sent(), 0);
        // Without a hash too.
        f.lookup->lookUpPost({{}, "r:" + QString(32, '0'), {}, false});
        SETTLED(State::Failed);
        QCOMPARE(f.sent(), 0);
        // A video only has its file.
        f.lookup->lookUpPost({QString(32, 'a'), "r:" + QString(32, '0'), {}, true});
        SETTLED(State::NoMatchVideo);
    }

    void aPostsPictureIsSent()
    {
        Fixture f;
        f.saveKey();
        // The booru's file, as the media cache fetches it.
        const QByteArray bytes = png(qRgb(1, 2, 200));
        FakeHttpServer media([&](const FakeRequest &) {
            FakeResponse r;
            r.add("Content-Type", "image/png");
            r.body = bytes;
            return r;
        });
        qobject_cast<GelbooruFetcher *>(f.tb.backend->fetcher())
            ->setTestHostOverride("img3.gelbooru.com", QUrl(media.baseUrl()));
        const QString ref = f.tb.backend->remoteMedia().remember(
            QUrl("https://img3.gelbooru.com/images/aa/bb/" + QString(32, 'c') + ".png"));
        f.lookup->lookUpPost({QString(32, 'c'), ref, {}, false});
        SETTLED(State::NoMatch);
        QCOMPARE(f.sent(), 1);
        QCOMPARE(f.lookup->status().picture.size(), QSize(60, 40));
    }
};

QTEST_MAIN(TstImageLookup)
#include "tst_imagelookup.moc"
