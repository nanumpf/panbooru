#include "backend/downloads/searchdownloadservice.h"
#include "backend/downloads/searchdownloadstore.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
#include "backend/source/booruregistry.h"
#include "backend/source/gelbooruclient.h"
#include "backendtestutil.h"
#include "core/downloadmanifest.h"
#include "core/embedxmp.h"
#include "heldsecretstore.h"
#include "jobsfakes.h"
#include "svccall.h"

#include <QDir>
#include <QRegularExpression>
#include <QtTest>
#include <atomic>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

using namespace panbooru;
using backend::Backend;
using backend::Result;
using backend::SearchDownloadService;

namespace
{
/// A fake Gelbooru over the posts base..base+total-1, answering the id walk (`id:<N`, `id:>=M`,
/// `limit`) and single-post lookups (`id=`). Tag lookups answer nothing (every tag is general).
struct Upstream {
    int total = 250;
    int base = 1000;
    QSet<int> gone;
    bool ignoreBelow =
        false; ///< Answer as if `id:<N` were not there (a search Gelbooru does not page).
    /// Another booru (an XML reply with posts on this host), empty for Gelbooru. Its tag `cat`
    /// is a character; it rates posts listed in `questionable` "q", the others "g".
    QString host;
    QSet<int> questionable;

    QByteArray answer(const QUrlQuery &q) const
    {
        if (!host.isEmpty())
            return answerXml(q);
        if (q.queryItemValue("s") == QLatin1String("tag"))
            return QByteArray("{\"tag\":[]}");
        QJsonArray posts;
        int matching = total;
        if (q.hasQueryItem("id")) {
            const int id = q.queryItemValue("id").toInt();
            if (id >= base && id < base + total && !gone.contains(id))
                posts.append(jobstest::gelbooruPost(id));
        } else {
            const QString tags = q.queryItemValue("tags", QUrl::FullyDecoded);
            static const QRegularExpression below(QStringLiteral("(?:^| )id:<(\\d+)"));
            static const QRegularExpression from(QStringLiteral("(?:^| )id:>=(\\d+)"));
            int upper = base + total;
            int lower = base;
            if (const auto m = below.match(tags); m.hasMatch() && !ignoreBelow)
                upper = qMin(upper, m.captured(1).toInt());
            if (const auto m = from.match(tags); m.hasMatch())
                lower = qMax(lower, m.captured(1).toInt());
            const int limit = q.queryItemValue("limit").toInt();
            for (int id = upper - 1; id >= lower && posts.size() < limit; --id)
                if (!gone.contains(id))
                    posts.append(jobstest::gelbooruPost(id));
            // Gelbooru counts the posts matching the whole tag string, id bounds included.
            matching = 0;
            for (int id = lower; id < upper; ++id)
                if (!gone.contains(id))
                    ++matching;
        }
        QJsonObject o{
            {"@attributes", QJsonObject{{"limit", 100}, {"offset", 0}, {"count", matching}}}};
        if (!posts.isEmpty())
            o.insert("post", posts);
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }

    QByteArray answerXml(const QUrlQuery &q) const
    {
        if (q.queryItemValue("s") == QLatin1String("tag")) {
            const QString name = q.queryItemValue("name", QUrl::FullyDecoded);
            return jobstest::booruTagsXml(name == QLatin1String("cat")
                                              ? QList<std::pair<QString, int>>{{"cat", 4}}
                                              : QList<std::pair<QString, int>>{});
        }
        const bool tagInfo = q.queryItemValue("fields") == QLatin1String("tag_info");
        const auto post = [this, tagInfo](int id) {
            if (tagInfo) // rule34.xxx: each post's tags with their categories, as JSON
                return QJsonDocument(
                           QJsonObject{{"id", id},
                                       {"tags", QStringLiteral("cat tag%1").arg(id)},
                                       {"tag_info",
                                        QJsonArray{QJsonObject{{"tag", "cat"},
                                                               {"type", "character"},
                                                               {"count", 5}},
                                                   QJsonObject{{"tag", QStringLiteral("tag%1").arg(id)},
                                                               {"type", "tag"},
                                                               {"count", 1}}}}})
                    .toJson(QJsonDocument::Compact);
            return jobstest::booruPostXml(host, id, questionable.contains(id) ? "q" : "g");
        };
        QList<QByteArray> posts;
        int matching = 0;
        if (q.hasQueryItem("id")) {
            const int id = q.queryItemValue("id").toInt();
            if (id >= base && id < base + total && !gone.contains(id)) {
                posts.append(post(id));
                matching = 1;
            }
        } else {
            const QString tags = q.queryItemValue("tags", QUrl::FullyDecoded);
            static const QRegularExpression below(QStringLiteral("(?:^| )id:<(\\d+)"));
            int upper = base + total;
            if (const auto m = below.match(tags); m.hasMatch())
                upper = qMin(upper, m.captured(1).toInt());
            const int limit = q.queryItemValue("limit").toInt();
            for (int id = upper - 1; id >= base && posts.size() < limit; --id)
                if (!gone.contains(id))
                    posts.append(post(id));
            for (int id = base; id < upper; ++id)
                matching += gone.contains(id) ? 0 : 1;
        }
        if (tagInfo)
            return posts.isEmpty() ? QByteArray() : "[" + posts.join(',') + "]";
        return jobstest::booruPostsXml(matching, posts);
    }
};

void addBooru(Backend &b, const QString &id)
{
    for (const auto &profile : core::knownBoorus())
        if (profile.id == id) {
            const Result r = runOn(b, &backend::BooruRegistry::add, profile, QByteArray());
            QVERIFY2(r.ok, qPrintable(r.message));
            return;
        }
    QFAIL("unknown booru");
}

int idOf(const QUrl &url)
{
    return QFileInfo(url.fileName()).completeBaseName().toInt();
}

FakeFetcher *install(Backend &b, const Upstream &up)
{
    auto fake = std::make_unique<FakeFetcher>();
    FakeFetcher *raw = fake.get();
    raw->handler = [&up](const QUrlQuery &q) { return std::optional<QByteArray>(up.answer(q)); };
    raw->mediaHandler = [](const QUrl &url) {
        return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
    };
    b.setFetcher(std::move(fake));
    return raw;
}

QJsonObject request(const QString &folder, const QJsonObject &extra = {})
{
    QJsonObject r{{"source", "gelbooru"},
                  {"query", "cat"},
                  {"rating", QJsonArray()},
                  {"media", QJsonArray()},
                  {"name", "cat"},
                  {"folder", folder},
                  {"template", "{id}.{ext}"},
                  {"sidecars", QJsonArray()},
                  {"limit", 0},
                  {"videos", true},
                  {"excludedIds", QJsonArray()}};
    for (auto it = extra.begin(); it != extra.end(); ++it)
        r.insert(it.key(), it.value());
    return r;
}

QString create(Backend &b, const QJsonObject &body)
{
    const Result r = runOn(b, &SearchDownloadService::create, body);
    if (!r.ok)
        qWarning() << "create failed" << r.code << r.message;
    return r.data.toObject().value("download").toObject().value("id").toString();
}

QString stateOf(Backend &b, const QString &id)
{
    return jobstest::scalar(
               b, QStringLiteral("select state from search_downloads where id = '%1'").arg(id))
        .toString();
}

QStringList mediaFiles(const QString &folder)
{
    return QDir(folder).entryList({"*.jpg"}, QDir::Files, QDir::Name);
}

QStringList postTags(const FakeFetcher &fake)
{
    QStringList out;
    for (const QUrlQuery &q : fake.requests)
        if (q.queryItemValue("s") == QLatin1String("post") && !q.hasQueryItem("id"))
            out << q.queryItemValue("tags", QUrl::FullyDecoded);
    return out;
}

std::optional<core::DownloadManifest> manifestIn(const QString &folder)
{
    QFile f(folder + "/.panbooru.json");
    if (!f.open(QIODevice::ReadOnly))
        return std::nullopt;
    return core::parseDownloadManifest(f.readAll());
}

QHash<qint64, QString> recordedFiles(Backend &b)
{
    QHash<qint64, QString> out;
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.exec("select post_id, file from search_download_files where state = 'written'");
        while (q.next())
            out.insert(q.value(0).toLongLong(), q.value(1).toString());
    });
    return out;
}
/// Stores bytes as the item's ready original, as a finished original job would.
void storeOriginal(Backend &b, const QString &itemId, const QByteArray &bytes)
{
    const QString sha =
        QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    QDir().mkpath(b.paths().tmp());
    const QString tmp = b.paths().tmp() + "/seed-" + sha;
    QFile f(tmp);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(bytes);
    f.close();
    const QString rel = b.service<backend::OriginalStore>()->promoteFile(tmp, sha, "jpg");
    QVERIFY(!rel.isEmpty());
    bool ok = false;
    b.db().runBlocking([&](QSqlDatabase &db) {
        ok = backend::OriginalStore::recordOriginal(db, itemId, sha, rel, "image/jpeg",
                                                    bytes.size());
    });
    QVERIFY(ok);
}

QJsonObject viewOf(Backend &b, const QString &id)
{
    QJsonObject out;
    b.db().runBlocking([&](QSqlDatabase &db) {
        if (const auto row = backend::downloads::readDownload(db, id))
            out = backend::downloads::downloadView(db, *row);
    });
    return out;
}

QByteArray tinyJpeg()
{
    // SOI, a JFIF APP0, SOS, scan data, EOI.
    return QByteArray("\xff\xd8\xff\xe0\x00\x06JFIF\xff\xda\x00\x02\x12\x34\xff\xd9", 18);
}

QByteArray tinyPng()
{
    QByteArray out("\x89PNG\r\n\x1a\n", 8);
    out += QByteArray("\x00\x00\x00\x0dIHDR", 8) + QByteArray(13, '\x01') + QByteArray(4, '\0');
    out += QByteArray("\x00\x00\x00\x00IEND\xae\x42\x60\x82", 12);
    return out;
}

QByteArray tinyGif()
{
    return QByteArray("GIF89a\x01\x00\x01\x00\x00\x00\x00"
                      "\x2c\x00\x00\x00\x00\x01\x00\x01\x00\x00\x02\x02\x44\x01\x00;",
                      30);
}

QByteArray tinyMp4()
{
    auto box = [](const QByteArray &type, const QByteArray &payload) {
        const quint32 n = quint32(8 + payload.size());
        QByteArray size(4, '\0');
        size[0] = char(n >> 24);
        size[1] = char(n >> 16);
        size[2] = char(n >> 8);
        size[3] = char(n);
        return size + type + payload;
    };
    return box("ftyp", QByteArray("isom\0\0\x02\0isomiso2mp41", 20)) +
           box("moov", box("mvhd", QByteArray(100, '\0'))) + box("mdat", QByteArray(64, '\x11'));
}

QByteArray md5(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex();
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

int rowCount(Backend &b)
{
    return jobstest::scalar(b, "select count(*) from search_downloads").toInt();
}

backend::FetchResult rateLimited(qint64 retryAfterMs)
{
    backend::FetchResult r;
    r.status = 429;
    r.errorCode = QStringLiteral("RATE_LIMITED");
    r.error = QStringLiteral("Too many requests");
    r.retryAfterMs = retryAfterMs;
    return r;
}

/// Answers every API request with a rate limit of a minute.
class RateLimitedApi : public FakeFetcher
{
public:
    int asked = 0;
    void fetch(const QUrl &, backend::FetchKind, QObject *context, Done done, qint64) override
    {
        ++asked;
        QTimer::singleShot(0, context, [done = std::move(done)] { done(rateLimited(60000)); });
    }
};

/// A FakeFetcher whose API answers `apiResult` first, where that has one.
class FlakyApi : public FakeFetcher
{
public:
    std::function<std::optional<backend::FetchResult>(const QUrlQuery &)> apiResult;
    void fetch(const QUrl &url, backend::FetchKind kind, QObject *context, Done done,
               qint64 maxBytes) override
    {
        if (const auto r = apiResult ? apiResult(QUrlQuery(url)) : std::nullopt) {
            requests.append(QUrlQuery(url));
            QTimer::singleShot(0, context, [done = std::move(done), r] { done(*r); });
            return;
        }
        FakeFetcher::fetch(url, kind, context, std::move(done), maxBytes);
    }
};

/// Answers tag requests with `tagResult` where it gives one; the rest is FakeFetcher.
class FailingTagApi : public FakeFetcher
{
public:
    int tagRequests = 0;
    std::function<std::optional<backend::FetchResult>(const QString &name)> tagResult;
    void fetch(const QUrl &url, backend::FetchKind kind, QObject *context, Done done,
               qint64 maxBytes) override
    {
        const QUrlQuery q(url);
        if (q.queryItemValue("s") == QLatin1String("tag")) {
            ++tagRequests;
            if (const auto r = tagResult(q.queryItemValue("name", QUrl::FullyDecoded))) {
                QTimer::singleShot(0, context, [done = std::move(done), r = *r] { done(r); });
                return;
            }
        }
        FakeFetcher::fetch(url, kind, context, std::move(done), maxBytes);
    }
};

FailingTagApi *installFailingTags(
    Backend &b, const Upstream &up,
    std::function<std::optional<backend::FetchResult>(const QString &)> tagResult)
{
    auto owned = std::make_unique<FailingTagApi>();
    FailingTagApi *raw = owned.get();
    raw->handler = [&up](const QUrlQuery &q) { return std::optional<QByteArray>(up.answer(q)); };
    raw->mediaHandler = [](const QUrl &url) {
        return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
    };
    raw->tagResult = std::move(tagResult);
    b.setFetcher(std::move(owned));
    return raw;
}

backend::FetchResult answered(int status, const QByteArray &body)
{
    backend::FetchResult r;
    r.status = status;
    r.body = body;
    if (status != 200) {
        r.errorCode = QStringLiteral("HTTP_%1").arg(status);
        r.error = QStringLiteral("HTTP %1").arg(status);
    }
    return r;
}

/// Refuses the first tag request as the fetcher does after a 429 or 5xx; the rest is FakeFetcher.
class BusyTagApi : public FakeFetcher
{
public:
    int tagRequests = 0;
    void fetch(const QUrl &url, backend::FetchKind kind, QObject *context, Done done,
               qint64 maxBytes) override
    {
        if (QUrlQuery(url).queryItemValue("s") == QLatin1String("tag") && ++tagRequests == 1) {
            QTimer::singleShot(0, context, [done = std::move(done)] { done(rateLimited(50)); });
            return;
        }
        FakeFetcher::fetch(url, kind, context, std::move(done), maxBytes);
    }
};

void execSql(Backend &b, const QString &statement)
{
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        QVERIFY2(q.exec(statement), qPrintable(q.lastError().text()));
    });
}

SearchDownloadService *service(Backend &b)
{
    return b.service<SearchDownloadService>();
}
} // namespace

// Search downloads: the walk (docs/features/search-downloads.md).
class TstSearchDownload : public QObject
{
    Q_OBJECT

private slots:
    void init() { QVERIFY(m_out.isValid()); }

    void downloadsAllPosts()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/all";
        const QString id = create(*b, request(folder));
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 60000);
        const QStringList files = mediaFiles(folder);
        QCOMPARE(files.size(), 250);
        QFile one(folder + "/1100.jpg");
        QVERIFY(one.open(QIODevice::ReadOnly));
        QCOMPARE(one.readAll(), jobstest::mediaBytes(1100));
        const QStringList tags = postTags(*fake);
        QCOMPARE(tags.size(), 3);
        for (const QString &t : tags)
            QVERIFY2(t.endsWith("sort:id:desc"), qPrintable(t));
        QVERIFY(!tags.at(0).contains("id:<"));
        QVERIFY2(tags.at(1).contains("id:<1150"), qPrintable(tags.at(1)));
        QVERIFY2(tags.at(2).contains("id:<1050"), qPrintable(tags.at(2)));
        QCOMPARE(fake->pids(), QList<int>({0, 0, 0}));
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        QCOMPARE(manifest->posts.size(), 250);
        QCOMPARE(manifest->name, QStringLiteral("cat"));
        QVERIFY(!QDir(folder).entryList({"*.panbooru-part"}, QDir::Files).size());
    }

    void copiesSavedOriginals()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        // Gelbooru has no file for 1002: only the stored original can fill it in.
        fake->mediaHandler = [](const QUrl &url) {
            const int id = idOf(url);
            return id == 1002 ? std::optional<QByteArray>()
                              : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        const QJsonObject post{{"remoteId", "1002"},
                               {"tags", QJsonArray{"cat"}},
                               {"width", 100},
                               {"height", 200},
                               {"rating", "general"},
                               {"score", 1},
                               {"fileUrl", "https://img3.gelbooru.com/images/ab/cd/1002.jpg"}};
        const Result added = svc::addFavorite(*b, post);
        QVERIFY2(added.ok, qPrintable(added.message));
        const QString itemId = added.data.toObject().value("itemId").toString();
        QVERIFY(!itemId.isEmpty());
        storeOriginal(*b, itemId, jobstest::mediaBytes(1002));
        const QString folder = m_out.path() + "/copy";
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(fake->downloadsOf("1001.jpg"), 1);
        QFile f(folder + "/1002.jpg");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), jobstest::mediaBytes(1002));
        QCOMPARE(mediaFiles(folder).size(), 5);
        QCOMPARE(jobstest::scalar(*b, "select count(*) from saved_items").toInt(), 1);
        QCOMPARE(jobstest::scalar(*b, "select count(*) from favorites").toInt(), 1);
    }

    void sidecarsWritten()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        install(*b, up);
        const QString folder = m_out.path() + "/sidecars";
        const QString id = create(*b, request(folder, {{"sidecars", QJsonArray{"json", "txt"}}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QVERIFY(QFile::exists(folder + "/1002.jpg.txt"));
        QVERIFY(!QFile::exists(folder + "/1002.jpg.xmp"));
        QFile json(folder + "/1002.jpg.json");
        QVERIFY(json.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(json.readAll()).object().value("id").toInteger(), 1002);
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        QCOMPARE(manifest->posts.first().sidecars, QStringList({"1002.jpg.json", "1002.jpg.txt"}));
    }

    void limitStopsEarly()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        install(*b, up);
        const QString folder = m_out.path() + "/limit";
        const QString id = create(*b, request(folder, {{"limit", 30}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        const QStringList files = mediaFiles(folder);
        QCOMPARE(files.size(), 30);
        QVERIFY(files.contains("1249.jpg"));
        QVERIFY(!files.contains("1219.jpg"));
    }

    void excludedSkipped()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/excluded";
        const QString id = create(*b, request(folder, {{"excludedIds", QJsonArray{"1003"}}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder).size(), 4);
        QVERIFY(!QFile::exists(folder + "/1003.jpg"));
        QCOMPARE(fake->downloadsOf("1003.jpg"), 0);
    }

    // Several files at a time: one slow file does not hold the others back.
    void downloadsThreeAtOnce()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 10;
        FakeFetcher *fake = install(*b, up);
        fake->holdMedia = true;
        const QString id = create(*b, request(m_out.path() + "/parallel"));
        QTRY_COMPARE_WITH_TIMEOUT(fake->downloads.size(), 3, 10000);
        QTest::qWait(100);
        QCOMPARE(fake->downloads.size(), 3);
        QCOMPARE(viewOf(*b, id).value("written").toInt(), 0);
    }

    void resumesAfterRestart()
    {
        jobstest::DataDir data;
        const QString folder = m_out.path() + "/restart";
        Upstream up;
        up.total = 150;
        QString id;
        {
            auto b = data.open();
            FakeFetcher *fake = install(*b, up);
            int served = 0;
            fake->mediaHandler = [fake, &served](const QUrl &url) {
                if (++served == 40)
                    fake->holdMedia = true;
                return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
            };
            id = create(*b, request(folder));
            // Three posts are in flight at once: the 40th answer holds the next three.
            QTRY_COMPARE_WITH_TIMEOUT(fake->downloads.size(), 43, 10000);
            QCOMPARE(stateOf(*b, id), QStringLiteral("running"));
        }
        auto b = data.open();
        FakeFetcher *fake = install(*b, up);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 60000);
        QCOMPARE(fake->downloads.size(), 110);
        const QStringList files = mediaFiles(folder);
        QCOMPARE(files.size(), 150);
        for (const QString &f : files)
            QVERIFY2(!f.contains(" ("), qPrintable(f));
        QVERIFY(QDir(folder).entryList({"*.panbooru-part"}, QDir::Files).isEmpty());
    }

    void collidingNamesStayStableAcrossRestart()
    {
        jobstest::DataDir data;
        const QString folder = m_out.path() + "/colliding";
        Upstream up;
        up.total = 30;
        QString id;
        QHash<qint64, QString> before;
        {
            auto b = data.open();
            FakeFetcher *fake = install(*b, up);
            int served = 0;
            fake->mediaHandler = [fake, &served](const QUrl &url) {
                if (++served == 10)
                    fake->holdMedia = true;
                return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
            };
            id = create(*b, request(folder, {{"template", "{rating}.{ext}"}}));
            QTRY_COMPARE_WITH_TIMEOUT(fake->downloads.size(), 13, 10000); // three in flight
            QTRY_COMPARE_WITH_TIMEOUT(recordedFiles(*b).size(), 10, 5000);
            before = recordedFiles(*b);
        }
        auto b = data.open();
        install(*b, up);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        const QHash<qint64, QString> after = recordedFiles(*b);
        QCOMPARE(after.size(), 30);
        for (auto it = before.cbegin(); it != before.cend(); ++it)
            QCOMPARE(after.value(it.key()), it.value());
        const QStringList files = mediaFiles(folder);
        QCOMPARE(files.size(), 30);
        QVERIFY(files.contains("general.jpg"));
        QVERIFY(files.contains("general (30).jpg"));
        QCOMPARE(QSet<QString>(after.cbegin(), after.cend()).size(), 30);
    }

    void embedsTagsIntoJpegPngGifAndMp4()
    {
        jobstest::mediaOverrides() = {{1000, tinyJpeg()}, {1001, tinyPng()}, {1003, tinyGif()}, {1004, tinyMp4()}};
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 5; // 1002 stays `bytes-1002`: not an image, written as it is
        install(*b, up);
        const QString folder = m_out.path() + "/embed";
        const QString id = create(*b, request(folder, {{"sidecars", QJsonArray{"xmp"}}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        const QByteArray jpeg = readAll(folder + "/1000.jpg");
        const QByteArray png = readAll(folder + "/1001.jpg");
        QVERIFY(jpeg.contains("tag1000"));
        QVERIFY(jpeg.contains("md5:" + md5(tinyJpeg())));
        QVERIFY(png.contains("XML:com.adobe.xmp"));
        QCOMPARE(core::stripXmp(jpeg), std::optional<QByteArray>(tinyJpeg()));
        QCOMPARE(core::stripXmp(png), std::optional<QByteArray>(tinyPng()));
        QCOMPARE(readAll(folder + "/1002.jpg"), jobstest::mediaBytes(1002));
        const QByteArray gif = readAll(folder + "/1003.jpg");
        const QByteArray mp4 = readAll(folder + "/1004.jpg");
        QVERIFY(gif.contains("XMP DataXMP"));
        QVERIFY(mp4.startsWith(tinyMp4()));
        QVERIFY(mp4.contains("tag1004"));
        QCOMPARE(core::stripXmp(gif), std::optional<QByteArray>(tinyGif()));
        QCOMPARE(core::stripXmp(mp4), std::optional<QByteArray>(tinyMp4()));
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        QHash<QString, core::DownloadedPost> posts;
        for (const auto &p : manifest->posts)
            posts.insert(p.id, p);
        QVERIFY(posts.value("1000").embedded);
        QVERIFY(posts.value("1001").embedded);
        QVERIFY(!posts.value("1002").embedded);
        QVERIFY(posts.value("1003").embedded);
        QVERIFY(posts.value("1004").embedded);
        QCOMPARE(posts.value("1004").size, tinyMp4().size());
        // The manifest describes the original, so another Panbooru can check it.
        QCOMPARE(posts.value("1000").size, tinyJpeg().size());
        QCOMPARE(posts.value("1000").sha256,
                 QString::fromLatin1(QCryptographicHash::hash(tinyJpeg(), QCryptographicHash::Sha256).toHex()));
        jobstest::mediaOverrides().clear();
    }

    void embedOffWritesTheOriginal()
    {
        jobstest::mediaOverrides() = {{1000, tinyJpeg()}};
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 1;
        install(*b, up);
        const QString folder = m_out.path() + "/plain";
        const QString id = create(*b, request(folder, {{"embed", false}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(readAll(folder + "/1000.jpg"), tinyJpeg());
        QVERIFY(!manifestIn(folder)->posts.first().embedded);
        jobstest::mediaOverrides().clear();
    }

    void embeddedButUnrecordedFileIsAdopted()
    {
        jobstest::mediaOverrides() = {{1001, tinyJpeg()}};
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/adopt-embedded";
        QVERIFY(QDir().mkpath(folder));
        core::DownloadedPost tagged;
        tagged.id = "1001";
        tagged.md5 = QString::fromLatin1(md5(tinyJpeg()));
        const auto embedded = core::embedXmp(tinyJpeg(), core::xmpPacket(tagged));
        QVERIFY(embedded);
        QFile pre(folder + "/1001.jpg");
        QVERIFY(pre.open(QIODevice::WriteOnly));
        pre.write(*embedded);
        pre.close();
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(fake->downloadsOf("1001.jpg"), 0);
        QCOMPARE(mediaFiles(folder), QStringList({"1000.jpg", "1001.jpg", "1002.jpg"}));
        QCOMPARE(readAll(folder + "/1001.jpg"), *embedded);
        // Not `manifestIn(folder)->posts` in the range-for: before C++23 the temporary optional
        // dies before the loop body runs.
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        for (const auto &p : manifest->posts)
            if (p.id == "1001") {
                QVERIFY(p.embedded);
                QCOMPARE(p.size, tinyJpeg().size());
            }
        jobstest::mediaOverrides().clear();
    }

    void embeddedMp4IsAdopted()
    {
        jobstest::mediaOverrides() = {{1000, tinyMp4()}};
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 1;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/adopt-mp4";
        QVERIFY(QDir().mkpath(folder));
        core::DownloadedPost tagged;
        tagged.id = "1000";
        const auto embedded = core::embedXmp(tinyMp4(), core::xmpPacket(tagged));
        QVERIFY(embedded);
        QFile pre(folder + "/1000.jpg");
        QVERIFY(pre.open(QIODevice::WriteOnly));
        pre.write(*embedded);
        pre.close();
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(fake->downloadsOf("1000.jpg"), 0);
        QCOMPARE(readAll(folder + "/1000.jpg"), *embedded);
        const auto p = manifestIn(folder)->posts.first();
        QVERIFY(p.embedded);
        QCOMPARE(p.size, tinyMp4().size());
        QCOMPARE(p.sha256, QString::fromLatin1(QCryptographicHash::hash(tinyMp4(), QCryptographicHash::Sha256).toHex()));
        jobstest::mediaOverrides().clear();
    }

    void renamedButUnrecordedFileIsAdopted()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/adopt";
        QVERIFY(QDir().mkpath(folder));
        QFile pre(folder + "/1001.jpg");
        QVERIFY(pre.open(QIODevice::WriteOnly));
        pre.write(jobstest::mediaBytes(1001));
        pre.close();
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(fake->downloadsOf("1001.jpg"), 0);
        QCOMPARE(mediaFiles(folder), QStringList({"1000.jpg", "1001.jpg", "1002.jpg"}));
        QCOMPARE(manifestIn(folder)->posts.size(), 3);
    }

    void otherFileWithSameNameIsKept()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 1;
        install(*b, up);
        const QString folder = m_out.path() + "/keep";
        QVERIFY(QDir().mkpath(folder));
        QFile pre(folder + "/1000.jpg");
        QVERIFY(pre.open(QIODevice::WriteOnly));
        pre.write("someone else's file");
        pre.close();
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder), QStringList({"1000 (2).jpg", "1000.jpg"}));
        QFile mine(folder + "/1000 (2).jpg");
        QVERIFY(mine.open(QIODevice::ReadOnly));
        QCOMPARE(mine.readAll(), jobstest::mediaBytes(1000));
    }

    void safeWorkspaceFreezesGeneral()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 150;
        FakeFetcher *fake = install(*b, up);
        b->setSafeMode(true);
        const QString id = create(*b, request(m_out.path() + "/safe"));
        b->setSafeMode(false);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 60000);
        const QStringList tags = postTags(*fake);
        QCOMPARE(tags.size(), 2);
        for (const QString &t : tags)
            QVERIFY2(t.contains("rating:general"), qPrintable(t));
    }

    void blacklistFrozen()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 150;
        FakeFetcher *fake = install(*b, up);
        core::BlacklistList list;
        list.tags = {QStringLiteral("dog")};
        b->setBlacklist(QStringLiteral("ws"), list);
        const QString id = create(*b, request(m_out.path() + "/blacklist"));
        b->setBlacklist(QStringLiteral("ws"), {});
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 60000);
        const QStringList tags = postTags(*fake);
        QCOMPARE(tags.size(), 2);
        for (const QString &t : tags)
            QVERIFY2(t.contains("-dog"), qPrintable(t));
    }

    // G98: a view searched with its blacklist switched off is downloaded as it shows.
    void blacklistSwitchedOffIsFollowed()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        core::BlacklistList list;
        list.tags = {QStringLiteral("dog")};
        b->setBlacklist(QStringLiteral("ws"), list);
        const QString id =
            create(*b, request(m_out.path() + "/blacklist-off", {{"blacklistOff", true}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 60000);
        const QStringList tags = postTags(*fake);
        QVERIFY(!tags.isEmpty());
        for (const QString &t : tags)
            QVERIFY2(!t.contains("-dog"), qPrintable(t));
    }

    void createValidates()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        install(*b, up);
        Result r = runOn(*b, &SearchDownloadService::create, request(QString()));
        QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
        QCOMPARE(r.message, QStringLiteral("Choose a folder"));
        r = runOn(*b, &SearchDownloadService::create, request(QStringLiteral("relative/path")));
        QCOMPARE(r.message, QStringLiteral("Choose a folder"));
        r = runOn(*b, &SearchDownloadService::create,
                  request(m_out.path() + "/x", {{"template", "{nope}"}}));
        QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
        QCOMPARE(r.message, QStringLiteral("Unknown token {nope}"));
    }

    // A download of another booru's search asks that booru, writes bare ids and keeps only what
    // the search would have shown; its sidecars and manifest name the booru.
    void sidecarsNameTheBooru()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 5;
        up.questionable = {1001};
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/safebooru";
        const QString id = create(
            *b, request(folder, {{"booru", "safebooru.org"},
                                 {"query", "{cat ~ dog}"},
                                 {"rating", QJsonArray{"General"}},
                                 {"template", "{character}_{id}.{ext}"},
                                 {"sidecars", QJsonArray{"json", "xmp"}},
                                 {"excludedIds", QJsonArray{"safebooru.org:1003", "1004"}}}));
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        for (const QUrl &url : fake->urls)
            QCOMPARE(url.host(), QStringLiteral("safebooru.org"));
        const QStringList tags = postTags(*fake);
        QVERIFY2(tags.first().startsWith("( cat ~ dog ) rating:general"), qPrintable(tags.first()));
        // 1001 is rated questionable, 1003 excluded; the bare 1004 is a Gelbooru id.
        QCOMPARE(mediaFiles(folder),
                 QStringList({"cat_1000.jpg", "cat_1002.jpg", "cat_1004.jpg"}));
        QFile json(folder + "/cat_1002.jpg.json");
        QVERIFY(json.open(QIODevice::ReadOnly));
        const QJsonObject sidecar = QJsonDocument::fromJson(json.readAll()).object();
        QCOMPARE(sidecar.value("category").toString(), QStringLiteral("safebooru.org"));
        QCOMPARE(sidecar.value("id").toInteger(), 1002);
        QCOMPARE(sidecar.value("tags_character").toString(), QStringLiteral("cat"));
        QCOMPARE(sidecar.value("panbooru").toObject().value("page").toString(),
                 QStringLiteral("https://safebooru.org/index.php?page=post&s=view&id=1002"));
        QFile xmp(folder + "/cat_1002.jpg.xmp");
        QVERIFY(xmp.open(QIODevice::ReadOnly));
        QVERIFY(xmp.readAll().contains("safebooru.org:1002"));
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        QCOMPARE(manifest->search.value("booru").toString(), QStringLiteral("safebooru.org"));
        QCOMPARE(manifest->posts.size(), 3);
        for (const auto &post : manifest->posts)
            QCOMPARE(post.source, QStringLiteral("safebooru.org"));
        QCOMPARE(jobstest::scalar(*b, "select excluded_ids from search_downloads").toString(),
                 QStringLiteral("[\"1003\"]"));
    }

    // G40: a download on another booru goes on while a safe workspace is held (or none is, at
    // launch and between two workspaces), and so do its tag lookups: names, sidecars and the
    // manifest keep the categories.
    void tagCategoriesSurviveASafeWorkspace()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        fake->holdIf = [](const QUrlQuery &q) { return q.queryItemValue("s") == "post"; };
        const QString folder = m_out.path() + "/safe-switch";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"},
                                                      {"template", "{character}_{id}.{ext}"},
                                                      {"sidecars", QJsonArray{"json"}}}));
        QTRY_COMPARE(fake->pending.size(), 1);
        b->setSafeMode(true);
        fake->holdIf = nullptr;
        fake->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder),
                 QStringList({"cat_1000.jpg", "cat_1001.jpg", "cat_1002.jpg"}));
        const QJsonObject sidecar =
            QJsonDocument::fromJson(readAll(folder + "/cat_1002.jpg.json")).object();
        QCOMPARE(sidecar.value("tags_character").toString(), QStringLiteral("cat"));
    }

    // A saved original is copied only for that post or the same file from another booru, never
    // for another booru's post with the same number.
    void savedOriginalOfTheSameFileOnly()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        // Gelbooru's 1001 is another file; Gelbooru's 9 is the very file of safebooru's 1002.
        const auto save = [&](const QString &remoteId, const QByteArray &bytes) {
            const QJsonObject post{
                {"remoteId", remoteId},
                {"tags", QJsonArray{"cat"}},
                {"width", 100},
                {"height", 200},
                {"rating", "general"},
                {"md5", QString::fromLatin1(
                            QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex())},
                {"fileUrl", "https://img3.gelbooru.com/images/ab/cd/g" + remoteId + ".jpg"}};
            const Result added = svc::addFavorite(*b, post);
            QVERIFY2(added.ok, qPrintable(added.message));
            storeOriginal(*b, added.data.toObject().value("itemId").toString(), bytes);
        };
        save("1001", QByteArray("another file"));
        save("9", jobstest::mediaBytes(1002));
        const QString folder = m_out.path() + "/same-file";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(fake->downloadsOf("1001.jpg"), 1);
        QCOMPARE(fake->downloadsOf("1002.jpg"), 0);
        QFile f(folder + "/1001.jpg");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), jobstest::mediaBytes(1001));
    }

    // A booru switched off while its download runs fails the download with a readable message;
    // it keeps its files and continues where it stopped once the booru is back.
    void switchedOffMidDownloadFails()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        FakeFetcher *fake = install(*b, up);
        fake->holdIf = [](const QUrlQuery &q) { return q.queryItemValue("s") == "post"; };
        const QString folder = m_out.path() + "/switched-off";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"}}));
        QTRY_COMPARE(fake->pending.size(), 1);
        fake->flush();
        QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000); // the second batch is asked for
        QVERIFY(runOn(*b, &backend::BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        fake->flush(); // the batch already asked for is still downloaded
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("failed"), 20000);
        QCOMPARE(viewOf(*b, id).value("error").toString(),
                 QStringLiteral("Safebooru is switched off"));
        QCOMPARE(mediaFiles(folder).size(), 200);
        const int asked = int(postTags(*fake).size());
        QCOMPARE(asked, 2);
        QTest::qWait(100);
        QCOMPARE(int(postTags(*fake).size()), asked); // no retry loop

        QVERIFY(runOn(*b, &backend::BooruRegistry::setEnabled, QString("safebooru.org"), true).ok);
        fake->holdIf = nullptr;
        QVERIFY(runOn(*b, &SearchDownloadService::retry, id).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 20000);
        QCOMPARE(mediaFiles(folder).size(), 250);
        QVERIFY2(postTags(*fake).last().contains("id:<1050"), qPrintable(postTags(*fake).last()));
        for (const QUrl &url : fake->urls)
            QCOMPARE(url.host(), QStringLiteral("safebooru.org"));
    }

    // At launch a booru's keys are read after the downloads resume: a recovered download on a
    // booru that needs them waits for them instead of failing.
    void recoveredDownloadWaitsForPendingKeys()
    {
        jobstest::DataDir data;
        Upstream up;
        up.host = "rule34.xxx";
        up.total = 30;
        const QString folder = m_out.path() + "/pending-keys";
        const backend::BooruSecretKeys keys = backend::secretKeys("rule34.xxx");
        QString id;
        {
            auto b = data.open();
            addBooru(*b, "rule34.xxx");
            QVERIFY(b->secrets().set(keys.userId, "7"));
            QVERIFY(b->secrets().set(keys.apiKey, "k"));
            FakeFetcher *fake = install(*b, up);
            fake->hold = true;
            id = create(*b, request(folder, {{"booru", "rule34.xxx"}}));
            QTRY_COMPARE(fake->pending.size(), 1);
            QCOMPARE(stateOf(*b, id), QStringLiteral("running"));
        }
        auto held = std::make_unique<HeldSecretStore>(data.paths().root + "/secrets.json");
        HeldSecretStore *store = held.get();
        store->holding = true;
        auto b = std::make_unique<Backend>(data.paths(), std::move(held));
        QString err;
        QVERIFY2(b->open(&err), qPrintable(err));
        FakeFetcher *fake = install(*b, up);
        QTest::qWait(150);
        QVERIFY(fake->requests.isEmpty());
        QCOMPARE(stateOf(*b, id), QStringLiteral("running"));
        store->release();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder).size(), 30);
        QCOMPARE(fake->requests.first().queryItemValue("api_key"), QStringLiteral("k"));
    }

    // Rule34.xxx tells a batch's tags in one request: no post looks up its tags one by one.
    void batchTagsInOneRequest()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "rule34.xxx");
        const backend::BooruSecretKeys keys = backend::secretKeys("rule34.xxx");
        QVERIFY(b->secrets().set(keys.userId, "7"));
        QVERIFY(b->secrets().set(keys.apiKey, "k"));
        Upstream up;
        up.host = "rule34.xxx";
        up.total = 30;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/rule34-tags";
        const QString id = create(*b, request(folder, {{"booru", "rule34.xxx"},
                                                      {"template", "{character}_{id}.{ext}"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder).size(), 30);
        QVERIFY(mediaFiles(folder).contains("cat_1007.jpg"));
        int tagInfo = 0;
        for (const QUrlQuery &q : fake->requests) {
            QVERIFY(q.queryItemValue("s") != QLatin1String("tag"));
            if (q.queryItemValue("fields") == QLatin1String("tag_info")) {
                ++tagInfo;
                QCOMPARE(q.queryItemValue("json"), QStringLiteral("1"));
                QCOMPARE(q.queryItemValue("api_key"), QStringLiteral("k"));
            }
        }
        QCOMPARE(tagInfo, 1);
    }

    // G146: a tag request that failed is not "no category": the post waits for its tags, so that
    // name, tag file and manifest are right. The post's other tag is answered at once.
    void failedTagLookupIsWaitedOut()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 1;
        auto api = std::make_unique<FlakyApi>();
        FlakyApi *fake = api.get();
        fake->handler = [&up](const QUrlQuery &q) {
            if (q.queryItemValue("s") == QLatin1String("tag") &&
                q.queryItemValue("name") == QLatin1String("tag1000"))
                return std::optional(jobstest::booruTagsXml({{"tag1000", 0}}));
            return std::optional(up.answer(q));
        };
        fake->mediaHandler = [](const QUrl &url) {
            return std::optional(jobstest::mediaBytes(idOf(url)));
        };
        int failures = 0;
        fake->apiResult = [&failures](const QUrlQuery &q) -> std::optional<backend::FetchResult> {
            if (q.queryItemValue("s") != QLatin1String("tag") ||
                q.queryItemValue("name") != QLatin1String("cat") || failures > 0)
                return std::nullopt;
            ++failures;
            backend::FetchResult r;
            r.status = 503;
            r.errorCode = QStringLiteral("RATE_LIMITED");
            r.error = QStringLiteral("Upstream busy (HTTP 503)");
            return r;
        };
        b->setFetcher(std::move(api));
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/flaky-tags";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"},
                                                      {"template", "{character}_{id}.{ext}"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(failures, 1);
        QCOMPARE(mediaFiles(folder), QStringList{"cat_1000.jpg"});
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        QCOMPARE(manifest->posts.size(), 1);
        QVERIFY(manifest->posts.first().tags.contains({"character", {"cat"}}));
    }

    // A booru removed while its posts download fails the download as soon as a post fails,
    // without spending every post's attempts first.
    void removedMidDownloadFails()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        // The media host is refused once the booru is gone (here: from the start).
        fake->mediaResult = [](const QUrl &) {
            backend::FetchResult r;
            r.error = QStringLiteral("refused");
            r.errorCode = QStringLiteral("NETWORK");
            return std::optional<backend::FetchResult>(r);
        };
        service(*b)->setRetryDelayMs(500);
        const QString folder = m_out.path() + "/removed";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"}}));
        QTRY_VERIFY_WITH_TIMEOUT(!fake->downloads.isEmpty(), 10000);
        QVERIFY(runOn(*b, &backend::BooruRegistry::remove, QString("safebooru.org")).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("failed"), 3000);
        QCOMPARE(viewOf(*b, id).value("error").toString(),
                 QStringLiteral("safebooru.org was removed"));
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 0);
        for (int post = 1000; post < 1005; ++post)
            QVERIFY(fake->downloadsOf(QString::number(post) + ".jpg") <= 2);
        for (const QUrl &url : fake->urls)
            QCOMPARE(url.host(), QStringLiteral("safebooru.org"));
    }

    void unsupportedQueryIsRefused()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "tbib.org");
        addBooru(*b, "safebooru.org");
        Upstream up;
        FakeFetcher *fake = install(*b, up);
        QVERIFY(runOn(*b, &backend::BooruRegistry::setEnabled, QString("safebooru.org"), false).ok);
        for (const auto method : {&SearchDownloadService::create, &SearchDownloadService::preview}) {
            Result r = runOn(*b, method,
                             request(m_out.path() + "/tbib",
                                     {{"booru", "tbib.org"}, {"query", "{a ~ b}"}}));
            QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
            QCOMPARE(r.message, QStringLiteral("TBIB can't run this search"));
            // Animated or video, without the still images, is an OR group too.
            r = runOn(*b, method,
                      request(m_out.path() + "/tbib",
                              {{"booru", "tbib.org"},
                               {"media", QJsonArray{"Animated images", "Videos"}}}));
            QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
            QCOMPARE(r.message, QStringLiteral("TBIB can't run this search"));
            r = runOn(*b, method, request(m_out.path() + "/off", {{"booru", "safebooru.org"}}));
            QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
            QCOMPARE(r.message, QStringLiteral("Safebooru is switched off"));
            r = runOn(*b, method, request(m_out.path() + "/gone", {{"booru", "rule34.xxx"}}));
            QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
            QCOMPARE(r.message, QStringLiteral("rule34.xxx was removed"));
            QCOMPARE(runOn(*b, method, request(m_out.path() + "/bad", {{"booru", "a b"}})).code,
                     QStringLiteral("BAD_REQUEST"));
            // A Multi-Booru search never runs on just one of its boorus.
            for (const char *booru : {"gelbooru", "tbib.org"}) {
                r = runOn(*b, method,
                          request(m_out.path() + "/multi", {{"booru", booru}, {"multi", true}}));
                QCOMPARE(r.code, QStringLiteral("BAD_REQUEST"));
                QCOMPARE(r.message,
                         QStringLiteral("A Multi-Booru search can't be downloaded as a whole"));
            }
        }
        QCOMPARE(rowCount(*b), 0);
        QVERIFY(fake->requests.isEmpty());
        QVERIFY(runOn(*b, &SearchDownloadService::preview,
                      request(m_out.path() + "/gel", {{"booru", "gelbooru"}}))
                    .ok);
    }

    // A row from before boorus (no booru in its search) runs on Gelbooru.
    void oldRowsResume()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/old";
        QVERIFY(QDir().mkpath(folder));
        QString id;
        b->db().runBlocking([&](QSqlDatabase &db) {
            backend::downloads::NewDownload d;
            d.name = "cat";
            d.folder = folder;
            d.tags = "cat";
            d.search = QJsonObject{{"source", "gelbooru"}, {"query", "cat"}};
            d.options = QJsonObject{{"template", "{id}.{ext}"}};
            id = backend::downloads::insertDownload(db, d, 1);
        });
        service(*b)->kick();
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(fake->urls.first().host(), QStringLiteral("gelbooru.com"));
        QCOMPARE(mediaFiles(folder).size(), 3);
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        QCOMPARE(manifest->posts.first().source, QStringLiteral("gelbooru"));
    }

    void previewCounts()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        install(*b, up);
        const QString folder = m_out.path() + "/preview";
        Result r = runOn(*b, &SearchDownloadService::preview, request(folder));
        QVERIFY(r.ok);
        QCOMPARE(r.data.toObject().value("total").toInt(), 3);
        QCOMPARE(r.data.toObject().value("existing").toInt(), 0);
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        r = runOn(*b, &SearchDownloadService::preview, request(folder));
        QCOMPARE(r.data.toObject().value("existing").toInt(), 3);
    }

    void failingPostIsSkippedAfterThreeAttempts()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        fake->mediaHandler = [](const QUrl &url) {
            const int id = idOf(url);
            return id == 1002 ? std::optional<QByteArray>()
                              : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/skipped";
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        // Three attempts in the walk, three more in the automatic retry pass at the end.
        QCOMPARE(fake->downloadsOf("1002.jpg"), 6);
        QVERIFY(!QFile::exists(folder + "/1002.jpg"));
        const QJsonObject view = viewOf(*b, id);
        QCOMPARE(view.value("skipped").toInt(), 1);
        QCOMPARE(view.value("written").toInt(), 4);
    }

    void skippedPostsAreRetriedOnceWhenTheWalkEnds()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        auto failures = std::make_shared<std::atomic<int>>(0);
        fake->mediaHandler = [failures](const QUrl &url) {
            const int id = idOf(url);
            return id == 1002 && (*failures)++ < 3
                       ? std::optional<QByteArray>()
                       : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/autoretry";
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        QVERIFY(QFile::exists(folder + "/1002.jpg"));
        QCOMPARE(fake->downloadsOf("1002.jpg"), 4);
        QCOMPARE(fake->downloadsOf("1001.jpg"), 1);
        const QJsonObject view = viewOf(*b, id);
        QCOMPARE(view.value("skipped").toInt(), 0);
        QCOMPARE(view.value("written").toInt(), 5);
        QCOMPARE(view.value("phase").toString(), QStringLiteral("walk"));
        QCOMPARE(manifestIn(folder)->posts.size(), 5);
    }

    void retrySkippedRecovers()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        fake->mediaHandler = [](const QUrl &url) {
            const int id = idOf(url);
            return id == 1002 ? std::optional<QByteArray>()
                              : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/retryskipped";
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 1);
        fake->mediaHandler = [](const QUrl &url) {
            return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
        };
        const Result r = runOn(*b, &SearchDownloadService::retrySkipped, id);
        QVERIFY2(r.ok, qPrintable(r.message));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(folder + "/1002.jpg"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        const QJsonObject view = viewOf(*b, id);
        QCOMPARE(view.value("skipped").toInt(), 0);
        QCOMPARE(view.value("written").toInt(), 5);
        QCOMPARE(view.value("phase").toString(), QStringLiteral("walk"));
        QCOMPARE(fake->downloadsOf("1001.jpg"), 1);
        QCOMPARE(manifestIn(folder)->posts.size(), 5);
    }

    // G147: when the library can't store what became of a skipped post (its disk is full, the
    // folder is on another one), the download ends with a message instead of starting over on the
    // same post forever.
    void retrySkippedEndsWhenTheLibraryCannotStoreTheResult_data()
    {
        QTest::addColumn<bool>("deleted");
        QTest::newRow("downloaded") << false;
        QTest::newRow("deleted on the booru") << true;
    }

    void retrySkippedEndsWhenTheLibraryCannotStoreTheResult()
    {
        QFETCH(bool, deleted);
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 2;
        FakeFetcher *fake = install(*b, up);
        fake->mediaHandler = [](const QUrl &url) {
            const int id = idOf(url);
            return id == 1001 ? std::optional<QByteArray>()
                              : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        service(*b)->setRetryDelayMs(1);
        const QString folder = m_out.path() + (deleted ? "/full-deleted" : "/full-written");
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 1);

        fake->mediaHandler = [](const QUrl &url) {
            return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
        };
        if (deleted)
            up.gone.insert(1001);
        execSql(*b, "create trigger disk_full before insert on search_download_files begin select "
                    "raise(abort, 'database or disk is full'); end");
        fake->requests.clear();
        fake->downloads.clear();
        QVERIFY(runOn(*b, &SearchDownloadService::retrySkipped, id).ok);
        const auto asked = [&] { return fake->requests.size() + fake->downloads.size(); };
        constexpr int plenty = 40; // a few attempts are fine
        QTRY_VERIFY_WITH_TIMEOUT(asked() > plenty || stateOf(*b, id) == QLatin1String("failed"),
                                 10000);
        QVERIFY2(asked() <= plenty, qPrintable(QStringLiteral("%1 API requests, %2 downloads, files: %3")
                                                   .arg(fake->requests.size())
                                                   .arg(fake->downloads.size())
                                                   .arg(mediaFiles(folder).join(u' '))));
        QVERIFY(mediaFiles(folder).filter("1001").size() <= 1);
        QVERIFY(!viewOf(*b, id).value("error").toString().isEmpty());
    }

    // G147: `Retry skipped` that can't be stored says so and can be pressed again.
    void unstoredRetrySkippedKeepsTheSkipped()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 2;
        FakeFetcher *fake = install(*b, up);
        fake->mediaHandler = [](const QUrl &url) {
            const int id = idOf(url);
            return id == 1001 ? std::optional<QByteArray>()
                              : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        service(*b)->setRetryDelayMs(1);
        const QString folder = m_out.path() + "/unstored-retry-skipped";
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        fake->mediaHandler = [](const QUrl &url) {
            return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
        };
        // The files are taken back, then the row is refused.
        execSql(*b, "create trigger disk_full before update on search_downloads when old.state = "
                    "'done' begin select raise(fail, 'database or disk is full'); end");
        QCOMPARE(runOn(*b, &SearchDownloadService::retrySkipped, id).code, QString("INTERNAL"));
        QCOMPARE(stateOf(*b, id), QStringLiteral("done"));
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 1);
        execSql(*b, "drop trigger disk_full");
        QVERIFY(runOn(*b, &SearchDownloadService::retrySkipped, id).ok);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(folder + "/1001.jpg"), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 0);
    }

    // The same for the other buttons of a download nothing runs.
    void unstoredActionsAreErrors_data()
    {
        QTest::addColumn<QString>("state");
        QTest::newRow("pause") << "queued";
        QTest::newRow("resume") << "paused";
        QTest::newRow("retry") << "failed";
    }

    void unstoredActionsAreErrors()
    {
        QFETCH(QString, state);
        const auto method = state == "queued"   ? &SearchDownloadService::pause
                            : state == "paused" ? &SearchDownloadService::resume
                                                : &SearchDownloadService::retry;
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 1;
        install(*b, up);
        const QString id = create(*b, request(m_out.path() + "/unstored-act-" + state));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        execSql(*b, "update search_downloads set state = '" + state + "'");
        execSql(*b, "create trigger disk_full before update on search_downloads begin select "
                    "raise(fail, 'database or disk is full'); end");
        QCOMPARE(runOn(*b, method, id).code, QString("INTERNAL"));
        QCOMPARE(stateOf(*b, id), state);
        execSql(*b, "drop trigger disk_full");
        QVERIFY(runOn(*b, method, id).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QString(state == "queued" ? "paused" : "done"),
                                  10000);
        // A button that no longer fits (pressed twice) is no error.
        QVERIFY(runOn(*b, method, id).ok);
    }

    // G148: a batch whose progress can't be stored doesn't leave the row "running" with nothing
    // running it: once the library takes writes again, it goes on or shows an error.
    void unstoredProgressDoesNotStrandTheDownload()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        install(*b, up);
        service(*b)->setRetryDelayMs(10);
        // raise(fail) keeps the note of the refused update.
        execSql(*b, "create table refused (n integer)");
        execSql(*b, "create trigger disk_full before update on search_downloads when old.state = "
                    "'running' begin insert into refused values (1); select raise(fail, 'database "
                    "or disk is full'); end");
        const QString folder = m_out.path() + "/unstored";
        const QString id = create(*b, request(folder));
        QTRY_VERIFY_WITH_TIMEOUT(jobstest::scalar(*b, "select count(*) from refused").toInt() > 0,
                                 10000);
        QCOMPARE(stateOf(*b, id), QStringLiteral("running"));
        execSql(*b, "drop trigger disk_full");
        QTRY_VERIFY2_WITH_TIMEOUT(stateOf(*b, id) != QLatin1String("running"),
                                  service(*b)->busy() ? "still at work"
                                                      : "\"running\", but nothing runs it",
                                  10000);
        QTRY_VERIFY_WITH_TIMEOUT(QStringList({"done", "failed"}).contains(stateOf(*b, id)), 10000);
        if (stateOf(*b, id) == QLatin1String("failed"))
            QVERIFY(!viewOf(*b, id).value("error").toString().isEmpty());
        QCOMPARE(mediaFiles(folder).size(), 3);
    }

    // G148: the other ends of a download the library refuses to store: starting it, its failure, a
    // pause and a cancel. None leaves a row nothing runs once the library takes writes again.
    void unstoredEndingsAreStoredLater_data()
    {
        QTest::addColumn<QString>("refused"); // the trigger
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("state"); // in the end
        QTest::newRow("start") << "update on search_downloads when old.state = 'queued'" << "start"
                               << "done";
        QTest::newRow("failure") << "update on search_downloads when old.state = 'running'" << "fail"
                                 << "failed";
        QTest::newRow("pause") << "update on search_downloads when old.state = 'running'" << "pause"
                               << "paused";
        QTest::newRow("cancel") << "delete on search_downloads" << "cancel" << "";
    }

    void unstoredEndingsAreStoredLater()
    {
        QFETCH(QString, refused);
        QFETCH(QString, action);
        QFETCH(QString, state);
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        const bool waits = action == "pause" || action == "cancel";
        if (waits) // still at work when it is paused or cancelled
            fake->mediaResult = [](const QUrl &) { return std::optional(rateLimited(60000)); };
        service(*b)->setRetryDelayMs(10);
        execSql(*b, "create table refused (n integer)");
        execSql(*b, "create trigger disk_full before " + refused +
                        " begin insert into refused values (1); select raise(fail, 'database or "
                        "disk is full'); end");
        const auto refusals = [&] {
            return jobstest::scalar(*b, "select count(*) from refused").toInt();
        };
        const QString folder = m_out.path() + "/ending-" + action;
        const QString id = create(*b, request(folder));
        if (action == "fail")
            QVERIFY(QDir(folder).removeRecursively());
        if (waits) {
            QTRY_COMPARE(fake->downloads.size(), 3);
            // It stops all the same, so neither is an error.
            QVERIFY(runOn(*b, action == "pause" ? &SearchDownloadService::pause
                                                : &SearchDownloadService::cancel, id).ok);
        }
        if (action == "cancel") // deleted in a transaction, which takes the notes back as well
            QCOMPARE(stateOf(*b, id), QStringLiteral("running"));
        else
            QTRY_VERIFY_WITH_TIMEOUT(refusals() > 1, 10000); // refused, and tried again
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        execSql(*b, "drop trigger disk_full");
        if (state.isEmpty())
            QTRY_COMPARE_WITH_TIMEOUT(rowCount(*b), 0, 10000);
        else
            QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), state, 10000);
        if (action != "pause")
            return;
        fake->mediaResult = nullptr;
        QVERIFY(runOn(*b, &SearchDownloadService::resume, id).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder).size(), 3);
    }

    void retrySkippedKeepsDeletedPosts()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        fake->mediaHandler = [](const QUrl &url) {
            const int id = idOf(url);
            return id == 1002 ? std::optional<QByteArray>()
                              : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        service(*b)->setRetryDelayMs(10);
        const QString id = create(*b, request(m_out.path() + "/deleted"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        up.gone.insert(1002);
        QVERIFY(runOn(*b, &SearchDownloadService::retrySkipped, id).ok);
        QTRY_VERIFY_WITH_TIMEOUT(
            jobstest::scalar(*b, "select error from search_download_files where post_id = 1002")
                    .toString() == QStringLiteral("Deleted on Gelbooru"),
            10000);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 1);
        QCOMPARE(fake->downloadsOf("1002.jpg"), 6);
    }

    // On another booru a skipped post fetched again by id is checked like the walk's replies: one
    // the search no longer asks for (its rating changed) counts as gone.
    void retrySkippedChecksAnotherBoorusReply()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 5;
        FakeFetcher *fake = install(*b, up);
        fake->mediaHandler = [](const QUrl &url) {
            const int id = idOf(url);
            return id == 1002 ? std::optional<QByteArray>()
                              : std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        service(*b)->setRetryDelayMs(10);
        const QString id =
            create(*b, request(m_out.path() + "/rerated",
                               {{"booru", "safebooru.org"}, {"rating", QJsonArray{"General"}}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(fake->downloadsOf("1002.jpg"), 6);
        fake->mediaHandler = [](const QUrl &url) {
            return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
        };
        up.questionable.insert(1002);
        QVERIFY(runOn(*b, &SearchDownloadService::retrySkipped, id).ok);
        QTRY_VERIFY_WITH_TIMEOUT(
            jobstest::scalar(*b, "select error from search_download_files where post_id = 1002")
                    .toString() == QStringLiteral("Deleted on Safebooru"),
            10000);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 1);
        QCOMPARE(fake->downloadsOf("1002.jpg"), 6);
        QVERIFY(!QFile::exists(m_out.path() + "/rerated/1002.jpg"));
    }

    void rateLimitIsWaitedOut()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        int limited = 0;
        fake->mediaResult = [&limited](const QUrl &url) -> std::optional<backend::FetchResult> {
            if (idOf(url) != 1001 || limited++ > 0)
                return std::nullopt;
            backend::FetchResult r;
            r.status = 429;
            r.errorCode = QStringLiteral("RATE_LIMITED");
            r.error = QStringLiteral("Too many requests");
            r.retryAfterMs = 50;
            return r;
        };
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/ratelimit";
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QVERIFY(QFile::exists(folder + "/1001.jpg"));
        QCOMPARE(fake->downloadsOf("1001.jpg"), 2);
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 0);
    }

    // G126: a rate limit is waited out (docs/features/search-downloads.md), also when it hits the
    // batch's tag request: the files are not named and tagged as if their artist were unknown.
    void rateLimitedTagRequestIsWaitedOut_data()
    {
        QTest::addColumn<bool>("someCached");
        QTest::newRow("no tag cached") << false;
        QTest::newRow("some tags cached") << true;
    }
    void rateLimitedTagRequestIsWaitedOut()
    {
        QFETCH(bool, someCached);
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        auto owned = std::make_unique<BusyTagApi>();
        BusyTagApi *fake = owned.get();
        fake->handler = [&up](const QUrlQuery &q) {
            if (q.queryItemValue("s") == QLatin1String("tag"))
                return std::optional<QByteArray>(
                    R"({"tag":[{"id":1,"name":"cat","count":5,"type":1,"ambiguous":0}]})");
            return std::optional<QByteArray>(up.answer(q));
        };
        fake->mediaHandler = [](const QUrl &url) {
            return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
        };
        b->setFetcher(std::move(owned));
        if (someCached)
            b->db().runBlocking([](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare("insert into source_tags (source, name, category, count, fetched_at) "
                          "values ('gelbooru', 'tag1001', 'general', 1, ?)");
                q.addBindValue(QDateTime::currentMSecsSinceEpoch());
                QVERIFY(q.exec());
            });
        service(*b)->setRetryDelayMs(10);
        const QString folder =
            m_out.path() + (someCached ? "/busy-tags-cached" : "/busy-tags");
        const QString id = create(*b, request(folder, {{"template", "{artist} - {id}.{ext}"},
                                                       {"sidecars", QJsonArray{"json"}}}));
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QVERIFY(fake->tagRequests >= 1);
        QCOMPARE(mediaFiles(folder),
                 QStringList({"cat - 1000.jpg", "cat - 1001.jpg", "cat - 1002.jpg"}));
        const QJsonObject sidecar =
            QJsonDocument::fromJson(readAll(folder + "/cat - 1001.jpg.json")).object();
        QCOMPARE(sidecar.value("tags_artist").toString(), QStringLiteral("cat"));
    }

    // G126: another booru is asked per post and tag; a refused lookup is asked again there too.
    void rateLimitedTagRequestOfAnotherBooruIsWaitedOut()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 3;
        auto owned = std::make_unique<BusyTagApi>();
        BusyTagApi *fake = owned.get();
        fake->handler = [&up](const QUrlQuery &q) {
            return std::optional<QByteArray>(up.answer(q));
        };
        fake->mediaHandler = [](const QUrl &url) {
            return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
        };
        b->setFetcher(std::move(owned));
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/busy-tags-safebooru";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"},
                                                       {"template", "{character} - {id}.{ext}"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QVERIFY(fake->tagRequests >= 2);
        QCOMPARE(mediaFiles(folder),
                 QStringList({"cat - 1000.jpg", "cat - 1001.jpg", "cat - 1002.jpg"}));
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 0);
    }

    // G126: one tag whose lookup is always refused neither holds up the download for good nor costs
    // the post its file or its other categories.
    void tagAlwaysRateLimitedEndsTheWait()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 3;
        FailingTagApi *fake = installFailingTags(*b, up, [](const QString &name) {
            return name == QLatin1String("tag1001") ? std::optional(rateLimited(10)) : std::nullopt;
        });
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/tag-always-busy";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"},
                                                       {"template", "{character} - {id}.{ext}"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder),
                 QStringList({"cat - 1000.jpg", "cat - 1001.jpg", "cat - 1002.jpg"}));
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 0);
        QVERIFY2(fake->tagRequests < 20, qPrintable(QString::number(fake->tagRequests)));
    }

    // G126: a booru whose tag list never gives a usable answer can still be downloaded from.
    void booruWithoutATagListStillGivesItsFiles_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("HTML page") << 200 << QByteArray("<!DOCTYPE html><html></html>");
        QTest::newRow("not found") << 404 << QByteArray();
        QTest::newRow("forbidden") << 403 << QByteArray("<html>Forbidden</html>");
        QTest::newRow("wants a key, none is stored")
            << 200 << QByteArray("<error>Missing authentication.</error>");
    }
    void booruWithoutATagListStillGivesItsFiles()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 40;
        FailingTagApi *fake = installFailingTags(
            *b, up, [&](const QString &) { return std::optional(answered(status, body)); });
        // The first file fails once: that is retried as ever, whatever the lookups used up.
        fake->mediaResult = [fake](const QUrl &url) -> std::optional<backend::FetchResult> {
            if (url.fileName() == QLatin1String("1039.jpg") && fake->downloadsOf("1039.jpg") == 1)
                return answered(404, {});
            return std::nullopt;
        };
        service(*b)->setRetryDelayMs(10);
        const QString folder =
            m_out.path() + QStringLiteral("/no-tag-list-%1-%2").arg(status).arg(body.size());
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder).size(), 40);
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 0);
        QCOMPARE(fake->downloadsOf("1039.jpg"), 2);
        // Two tags a post: the first few posts ask three times, the others once.
        QVERIFY2(fake->tagRequests < 40 * 2 * 2, qPrintable(QString::number(fake->tagRequests)));
    }

    // G126: a key rejected in the middle of a batch fails the download with that message; no post
    // is recorded as skipped for it.
    void keyRejectedByATagLookupFails()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        const backend::BooruSecretKeys keys = backend::secretKeys("safebooru.org");
        QVERIFY(b->secrets().set(keys.userId, "7"));
        QVERIFY(b->secrets().set(keys.apiKey, "k"));
        Upstream up;
        up.host = "safebooru.org";
        up.total = 3;
        bool rejected = true;
        installFailingTags(*b, up, [&rejected](const QString &) {
            return rejected ? std::optional(
                                  answered(200, "<error>Missing authentication.</error>"))
                            : std::nullopt;
        });
        service(*b)->setRetryDelayMs(10);
        const QString folder = m_out.path() + "/tag-key-rejected";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"},
                                                       {"template", "{character} - {id}.{ext}"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("failed"), 10000);
        QCOMPARE(viewOf(*b, id).value("error").toString(),
                 QStringLiteral("Safebooru rejected the credentials"));
        QCOMPARE(viewOf(*b, id).value("skipped").toInt(), 0);
        QVERIFY(mediaFiles(folder).isEmpty());

        rejected = false;
        QVERIFY(runOn(*b, &SearchDownloadService::retry, id).ok);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(mediaFiles(folder),
                 QStringList({"cat - 1000.jpg", "cat - 1001.jpg", "cat - 1002.jpg"}));
    }

    // G41: a cancel ends a download that only waits out a rate limit at once, not when the wait
    // is over (up to an hour with a Retry-After).
    void cancelEndsARateLimitWait_data()
    {
        QTest::addColumn<bool>("files");
        QTest::newRow("files") << true;
        QTest::newRow("batch request") << false;
    }
    void cancelEndsARateLimitWait()
    {
        QFETCH(bool, files);
        bool replied = false;
        Result reply;
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        if (files)
            fake->mediaResult = [](const QUrl &) { return std::optional(rateLimited(60000)); };
        else
            b->setFetcher(std::make_unique<RateLimitedApi>());
        service(*b)->setRetryDelayMs(10);
        const QString id = create(*b, request(m_out.path() + "/cancel-wait-" +
                                              QLatin1String(QTest::currentDataTag())));
        if (files)
            QTRY_COMPARE(fake->downloads.size(), 3);
        else
            QTRY_VERIFY(static_cast<RateLimitedApi *>(b->fetcher())->asked > 0);
        QTest::qWait(100); // the answers are in, the download waits
        service(*b)->cancel(id, [&](const Result &r) {
            replied = true;
            reply = r;
        });
        QVERIFY2(QTest::qWaitFor([&] { return replied; }, 5000),
                 "5 s after the cancel the download still waits out the rate limit");
        QVERIFY2(reply.ok, qPrintable(reply.message));
        QCOMPARE(rowCount(*b), 0);
    }

    // G41: nor does the breather before the retry pass hold up a cancel.
    void cancelEndsTheWaitBeforeTheRetryPass()
    {
        bool replied = false;
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 1;
        FakeFetcher *fake = install(*b, up);
        int failed = 0;
        fake->mediaResult = [&](const QUrl &) {
            if (++failed == 3) // the last attempt: what is waited for from here on is the breather
                service(*b)->setRetryDelayMs(60000);
            backend::FetchResult r;
            r.status = 500;
            r.errorCode = QStringLiteral("HTTP_500");
            return std::optional(r);
        };
        service(*b)->setRetryDelayMs(1);
        const QString id = create(*b, request(m_out.path() + "/cancel-breather"));
        QTRY_COMPARE(jobstest::scalar(*b, "select phase from search_downloads").toString(),
                     QStringLiteral("skipped"));
        QTest::qWait(100);
        QCOMPARE(failed, 3);
        service(*b)->cancel(id, [&](const Result &) { replied = true; });
        QVERIFY2(QTest::qWaitFor([&] { return replied; }, 5000),
                 "5 s after the cancel the download still waits for its retry pass");
        QCOMPARE(rowCount(*b), 0);
    }

    // G41: a paused download that was waiting out a rate limit does not hold up the next one.
    void pausedRateLimitWaitLetsTheNextDownloadStart()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        fake->mediaResult = [](const QUrl &) { return std::optional(rateLimited(60000)); };
        const QString first = create(*b, request(m_out.path() + "/pause-wait"));
        QTRY_COMPARE(fake->downloads.size(), 3);
        QTest::qWait(100);
        fake->mediaResult = nullptr; // the host answers again
        const QString second = create(*b, request(m_out.path() + "/pause-next"));
        QCOMPARE(stateOf(*b, second), QStringLiteral("queued"));
        QVERIFY(runOn(*b, &SearchDownloadService::pause, first).ok);
        QCOMPARE(stateOf(*b, first), QStringLiteral("paused"));
        QVERIFY2(QTest::qWaitFor([&] { return stateOf(*b, second) == "done"; }, 5000),
                 qPrintable("5 s after the pause the next download is " + stateOf(*b, second)));
    }

    void pauseAndResume()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 60;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/pause";
        const QString id = create(*b, request(folder));
        QTRY_VERIFY_WITH_TIMEOUT(fake->downloads.size() >= 10, 10000);
        Result r = runOn(*b, &SearchDownloadService::pause, id);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("download").toObject().value("state").toString(),
                 QStringLiteral("paused"));
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        const qsizetype stopped = fake->downloads.size();
        QVERIFY(stopped < 60);
        QTest::qWait(200);
        QCOMPARE(fake->downloads.size(), stopped);
        QCOMPARE(stateOf(*b, id), QStringLiteral("paused"));
        QVERIFY(manifestIn(folder));
        r = runOn(*b, &SearchDownloadService::resume, id);
        QVERIFY2(r.ok, qPrintable(r.message));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 20000);
        QCOMPARE(mediaFiles(folder).size(), 60);
        for (int post = 1000; post < 1060; ++post)
            QCOMPARE(fake->downloadsOf(QStringLiteral("%1.jpg").arg(post)), 1);
    }

    void cancelKeepsFilesAndManifest()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 60;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/cancel";
        const QString id = create(*b, request(folder));
        QTRY_VERIFY_WITH_TIMEOUT(fake->downloads.size() >= 10, 10000);
        const Result r = runOn(*b, &SearchDownloadService::cancel, id);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("removed").toBool(), true);
        QCOMPARE(rowCount(*b), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 5000);
        const QStringList files = mediaFiles(folder);
        QVERIFY(files.size() >= 10);
        QVERIFY(files.size() < 60);
        const auto manifest = manifestIn(folder);
        QVERIFY(manifest);
        QCOMPARE(manifest->posts.size(), files.size());
        QVERIFY(QDir(folder).entryList({"*.panbooru-part"}, QDir::Files | QDir::Hidden).isEmpty());
        QTest::qWait(200);
        QCOMPARE(mediaFiles(folder).size(), files.size());
    }

    // Bug hunt F14: a cancel that lands after the last post is written but before the final
    // batch commits replies {removed:true}, yet the row is committed as done and stays.
    void cancelDuringFinalCommitRemovesTheRow()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 1;
        install(*b, up);
        const QString folder = m_out.path() + "/cancel-final";
        bool sent = false, replied = false;
        Result reply;
        QString cancelled;
        QObject guard;
        connect(b.get(), &Backend::changed, &guard, [&](const QString &kind) {
            if (sent || kind != QLatin1String("downloads"))
                return;
            // Emitted from the last post's recordWritten callback, right before release() runs
            // fill() -> finishBatch() for the final batch.
            if (jobstest::scalar(*b, "select count(*) from search_download_files "
                                     "where state = 'written'")
                    .toInt() != 1)
                return;
            sent = true;
            cancelled = jobstest::scalar(*b, "select id from search_downloads").toString();
            service(*b)->cancel(cancelled, [&](const Result &r) {
                replied = true;
                reply = r;
            });
        });
        const QString id = create(*b, request(folder));
        QTRY_VERIFY_WITH_TIMEOUT(replied, 10000);
        QCOMPARE(cancelled, id);
        QVERIFY2(reply.ok, qPrintable(reply.message));
        QCOMPARE(reply.data.toObject().value("removed").toBool(), true);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 5000);
        // The reply said removed: the row must be gone.
        QCOMPARE(stateOf(*b, id), QString());
        QCOMPARE(rowCount(*b), 0);
    }

    void cancelQueuedRow()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        fake->holdMedia = true;
        const QString first = create(*b, request(m_out.path() + "/busy"));
        const QString second = create(*b, request(m_out.path() + "/waiting"));
        QCOMPARE(stateOf(*b, second), QStringLiteral("queued"));
        const Result r = runOn(*b, &SearchDownloadService::cancel, second);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(rowCount(*b), 1);
        QCOMPARE(stateOf(*b, first), QStringLiteral("running"));
    }

    void missingFolderFailsAndRetryContinues()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 150;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/unplugged";
        const QString away = m_out.path() + "/unplugged-away";
        bool removed = false;
        // The drive goes away during the second batch (1049..1000) and comes back with its files.
        fake->mediaHandler = [folder, away, &removed](const QUrl &url) {
            const int id = idOf(url);
            if (id == 1040 && !removed) {
                removed = true;
                QDir().rename(folder, away);
            }
            return std::optional<QByteArray>(jobstest::mediaBytes(id));
        };
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("failed"), 20000);
        QCOMPARE(viewOf(*b, id).value("error").toString(),
                 QStringLiteral("Folder is not available"));
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        QVERIFY(QDir().rename(away, folder));
        const Result r = runOn(*b, &SearchDownloadService::retry, id);
        QVERIFY2(r.ok, qPrintable(r.message));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 20000);
        for (int post = 1050; post < 1150; ++post)
            QCOMPARE(fake->downloadsOf(QStringLiteral("%1.jpg").arg(post)), 1);
        QCOMPARE(fake->downloadsOf("1040.jpg"), 2);
        QCOMPARE(mediaFiles(folder).size(), 150);
        QCOMPARE(manifestIn(folder)->posts.size(), 150);
        QCOMPARE(viewOf(*b, id).value("error").toString(), QString());
    }

    void dismissRemovesRow()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        install(*b, up);
        const QString folder = m_out.path() + "/dismiss";
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        const Result r = runOn(*b, &SearchDownloadService::dismiss, id);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("removed").toBool(), true);
        QCOMPARE(rowCount(*b), 0);
        QCOMPARE(mediaFiles(folder).size(), 3);
    }

    void totalStaysTheSearchCount()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        FakeFetcher *fake = install(*b, up);
        int served = 0;
        // Stop in the third batch, after two batches committed, to look at the total mid-way.
        fake->mediaHandler = [fake, &served](const QUrl &url) {
            if (++served == 230)
                fake->holdMedia = true;
            return std::optional<QByteArray>(jobstest::mediaBytes(idOf(url)));
        };
        const QString id = create(*b, request(m_out.path() + "/total"));
        QTRY_COMPARE_WITH_TIMEOUT(fake->downloads.size(), 233, 30000); // three in flight
        QCOMPARE(viewOf(*b, id).value("total").toInt(), 250);
    }

    void searchWithoutPostsHasATotalOfZero()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 0;
        install(*b, up);
        const QString id = create(*b, request(m_out.path() + "/none"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        QCOMPARE(viewOf(*b, id).value("total").toInt(-1), 0);
    }

    // A booru that claims a count of 0 next to its posts: all of them come, the total is unknown.
    void postsWithACountOfZeroAreDownloaded()
    {
        jobstest::DataDir data;
        auto b = data.open();
        addBooru(*b, "safebooru.org");
        Upstream up;
        up.host = "safebooru.org";
        up.total = 130; // two batches
        FakeFetcher *fake = install(*b, up);
        fake->handler = [&up](const QUrlQuery &q) {
            static const QRegularExpression count(QStringLiteral("<posts count=\"\\d+\""));
            return std::optional<QByteArray>(QString::fromUtf8(up.answer(q))
                                                 .replace(count, QStringLiteral("<posts count=\"0\""))
                                                 .toUtf8());
        };
        const QString folder = m_out.path() + "/claims-none";
        const QString id = create(*b, request(folder, {{"booru", "safebooru.org"}}));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 30000);
        QCOMPARE(mediaFiles(folder).size(), 130);
        QVERIFY(!viewOf(*b, id).contains("total"));
    }

    void unwritableFolderFails()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 30;
        FakeFetcher *fake = install(*b, up);
        const QString folder = m_out.path() + "/readonly";
        int served = 0;
        // The folder turns read-only after 5 files: the transfer cannot write its part file.
        fake->mediaResult = [folder, &served](const QUrl &) -> std::optional<backend::FetchResult> {
            if (++served == 6)
                QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
            if (served < 6)
                return std::nullopt;
            backend::FetchResult r;
            r.errorCode = QStringLiteral("IO");
            r.error = QStringLiteral("could not write the file");
            return r;
        };
        service(*b)->setRetryDelayMs(10);
        const QString id = create(*b, request(folder));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("failed"), 10000);
        QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                          QFileDevice::ExeOwner);
        const QJsonObject view = viewOf(*b, id);
        QCOMPARE(view.value("error").toString(), QStringLiteral("Folder can't be written to"));
        QCOMPARE(view.value("skipped").toInt(), 0);
        // Up to three of the first five were still being moved into place when it turned
        // read-only.
        const int written = view.value("written").toInt();
        QVERIFY2(written >= 2 && written <= 5, qPrintable(QString::number(written)));
    }

    void walkThatDoesNotPageFails()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 150;
        up.ignoreBelow = true;
        FakeFetcher *fake = install(*b, up);
        const QString id = create(*b, request(m_out.path() + "/nopaging"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("failed"), 20000);
        QCOMPARE(viewOf(*b, id).value("error").toString(),
                 QStringLiteral("Gelbooru did not page this search"));
        QVERIFY(postTags(*fake).size() <= 3);
        QCOMPARE(mediaFiles(m_out.path() + "/nopaging").size(), 100);
    }

    void pauseOrCancelRightAfterCreateStops()
    {
        // A pause or cancel may land while the row is being claimed; the run must still stop.
        for (int round = 0; round < 8; ++round) {
            jobstest::DataDir data;
            auto b = data.open();
            Upstream up;
            up.total = 150;
            FakeFetcher *fake = install(*b, up);
            const bool cancel = round % 2 == 1;
            const QString id =
                create(*b, request(m_out.path() + QStringLiteral("/claim%1").arg(round)));
            const Result r = cancel ? runOn(*b, &SearchDownloadService::cancel, id)
                                    : runOn(*b, &SearchDownloadService::pause, id);
            QVERIFY2(r.ok, qPrintable(r.message));
            QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
            const qsizetype requests = fake->requests.size();
            QTest::qWait(150);
            QCOMPARE(fake->requests.size(), requests);
            if (cancel) {
                QCOMPARE(rowCount(*b), 0);
                QCOMPARE(jobstest::scalar(*b, "select count(*) from search_download_files").toInt(),
                         0);
            } else {
                QCOMPARE(stateOf(*b, id), QStringLiteral("paused"));
            }
        }
    }

    // Bug hunt F13: a cancel of a queued row reads the row, writes its manifest and only then
    // deletes it. If the running download ends in between, pump() claims the row being cancelled
    // and a run starts that the delete never stops.
    void cancelOfQueuedRowRacingTheClaim()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        FakeFetcher *fake = install(*b, up);
        const QString folderA = m_out.path() + "/raceA";
        const QString folderB = m_out.path() + "/raceB";
        QVERIFY(QDir().mkpath(folderA));
        // A's manifest is a named pipe: A's final manifest write (on the service's one pool
        // thread) blocks until the test opens it, which holds A's end right where the test wants.
        const QByteArray pipe = QFile::encodeName(folderA + "/" + core::kDownloadManifestFile);
        QCOMPARE(::mkfifo(pipe.constData(), 0600), 0);

        // B is queued behind A.
        const QString idB = create(*b, request(folderB, {{"query", "dog"}, {"name", "dog"}}));
        QVERIFY(runOn(*b, &SearchDownloadService::pause, idB).ok);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        QCOMPARE(stateOf(*b, idB), QStringLiteral("paused"));
        const qsizetype filesBeforeB = mediaFiles(folderB).size();
        const QString idA = create(*b, request(folderA));
        QVERIFY(runOn(*b, &SearchDownloadService::pause, idA).ok);
        QVERIFY(runOn(*b, &SearchDownloadService::resume, idB).ok);
        QCOMPARE(stateOf(*b, idB), QStringLiteral("queued"));
        QTest::qWait(300);
        // A's run is stopping and stuck writing its manifest.
        QVERIFY(service(*b)->busy());
        QCOMPARE(stateOf(*b, idA), QStringLiteral("paused"));

        // The cancel sees A running (not B) and queues B's manifest write behind A's.
        bool replied = false;
        service(*b)->cancel(idB, [&](const Result &r) {
            replied = true;
            QVERIFY(r.ok);
        });
        QTest::qWait(300);
        QVERIFY(!replied);
        const qsizetype requestsBefore = fake->requests.size();

        // Release A: its run ends (endRun -> pump) just before the cancel's delete is queued.
        const int fd = ::open(pipe.constData(), O_WRONLY | O_NONBLOCK);
        QVERIFY2(fd >= 0, "A's manifest write is not waiting on the pipe");
        ::close(fd);

        QTRY_VERIFY_WITH_TIMEOUT(replied, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!service(*b)->busy(), 10000);
        QTest::qWait(300);
        QCOMPARE(rowCount(*b), 1); // A, paused

        QStringList afterCancel;
        for (qsizetype i = requestsBefore; i < fake->requests.size(); ++i) {
            const QUrlQuery &q = fake->requests.at(i);
            if (q.queryItemValue("s") == QLatin1String("post") && !q.hasQueryItem("id"))
                afterCancel << q.queryItemValue("tags", QUrl::FullyDecoded);
        }
        const int orphans = jobstest::scalar(*b, QStringLiteral("select count(*) from search_download_files "
                                                                "where download_id = '%1'")
                                                     .arg(idB))
                                .toInt();
        const QStringList filesB = mediaFiles(folderB);
        qWarning("after the cancel: batch requests %s; files in B's folder %s; rows for B %d",
                 qPrintable(afterCancel.join(" | ")), qPrintable(filesB.join(',')), orphans);
        QVERIFY2(afterCancel.filter("dog").isEmpty(), "the cancelled download fetched a batch");
        QVERIFY2(filesB.size() == filesBeforeB, "the cancelled download wrote files");
        QCOMPARE(orphans, 0);
    }

    void jobsListCarriesDownloads()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        install(*b, up);
        const QString id = create(*b, request(m_out.path() + "/joblist"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        const Result r = runOn(*b, &backend::JobService::list);
        QVERIFY(r.ok);
        const QJsonArray list = r.data.toObject().value("searchDownloads").toArray();
        QCOMPARE(list.size(), 1);
        QCOMPARE(list.first().toObject().value("id").toString(), id);
        QCOMPARE(list.first().toObject().value("written").toInt(), 3);
    }

    void controlsHideOtherWorkspaceRows()
    {
        jobstest::DataDir data;
        auto b = data.open();
        Upstream up;
        up.total = 3;
        install(*b, up);
        const QString id = create(*b, request(m_out.path() + "/hidden"));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*b, id), QStringLiteral("done"), 10000);
        b->setSafeMode(true);
        QCOMPARE(runOn(*b, &SearchDownloadService::dismiss, id).code, QStringLiteral("NOT_FOUND"));
        QCOMPARE(runOn(*b, &SearchDownloadService::pause, id).code, QStringLiteral("NOT_FOUND"));
        QCOMPARE(runOn(*b, &SearchDownloadService::cancel, id).code, QStringLiteral("NOT_FOUND"));
        QCOMPARE(rowCount(*b), 1);
    }

private:
    QTemporaryDir m_out;
};

QTEST_MAIN(TstSearchDownload)
#include "tst_searchdownload.moc"
