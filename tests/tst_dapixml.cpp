#include "backend/source/dapixml.h"
#include "backend/source/gelboorunormalize.h"
#include "core/booruprofile.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QtTest>

using namespace panbooru::backend;
using panbooru::core::BooruProfile;

namespace
{
QByteArray fixture(const QString &path)
{
    QFile f(QFileInfo(QStringLiteral(__FILE__)).absolutePath() + "/fixtures/" + path);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", qPrintable(path));
    return f.readAll();
}

BooruProfile profile(const QString &id)
{
    for (const BooruProfile &p : panbooru::core::knownBoorus())
        if (p.id == id)
            return p;
    qFatal("unknown booru %s", qPrintable(id));
}

QJsonObject convert(const QByteArray &xml)
{
    bool auth = true;
    const auto json = dapiXmlToJson(xml, &auth);
    if (!json || auth)
        qFatal("not converted");
    return *json;
}
} // namespace

class TstDapiXml : public QObject
{
    Q_OBJECT

private slots:
    void postsHaveDateMd5AndCount_data()
    {
        QTest::addColumn<QString>("booru");
        QTest::addColumn<qint64>("count");
        QTest::newRow("safebooru.org") << "safebooru.org" << qint64(3852884);
        QTest::newRow("tbib.org") << "tbib.org" << qint64(8048404);
        QTest::newRow("xbooru.com") << "xbooru.com" << qint64(12837);
        QTest::newRow("hypnohub.net") << "hypnohub.net" << qint64(36184);
        QTest::newRow("rule34.xxx") << "rule34.xxx" << qint64(9182736);
    }
    void postsHaveDateMd5AndCount()
    {
        QFETCH(QString, booru);
        QFETCH(qint64, count);
        const QJsonObject json = convert(fixture("boorus/" + booru + "/posts.xml"));
        QCOMPARE(gelbooru::totalCount(json), std::optional<qint64>(count));
        const auto posts = gelbooru::normalizePosts(json, profile(booru));
        QCOMPARE(posts.size(), 3);
        static const QRegularExpression hex32(QStringLiteral("^[0-9a-f]{32}$"));
        for (const gelbooru::Post &p : posts) {
            QVERIFY(p.json.value("postedAt").toInteger() > 1797000000000);
            QVERIFY2(hex32.match(p.md5).hasMatch(), qPrintable(p.md5));
            QVERIFY(p.json.value("width").toInteger() > 0);
            QVERIFY(p.json.value("height").toInteger() > 0);
            QVERIFY(!p.id.isEmpty());
            QCOMPARE(p.json.value("id").toString(), p.id); // the bare id
            QVERIFY(p.fileUrl.isValid() && !p.fileUrl.isEmpty());
            QVERIFY(!p.previewUrl.isEmpty());
            QVERIFY(QStringList({"general", "sensitive", "questionable", "explicit"})
                        .contains(p.json.value("rating").toString()));
            QVERIFY(!p.json.value("tags").toArray().isEmpty());
        }
    }

    void attributeTypesMatchGelbooruJson()
    {
        const QJsonObject json = convert(fixture("boorus/tbib.org/posts.xml"));
        const QJsonObject attrs = json.value("@attributes").toObject();
        QVERIFY(attrs.value("count").isDouble());
        QVERIFY(attrs.value("offset").isDouble());
        const QJsonObject post = json.value("post").toArray().first().toObject();
        QVERIFY(post.value("id").isDouble());
        QVERIFY(post.value("width").isDouble());
        QVERIFY(post.value("height").isDouble());
        QVERIFY(post.value("creator_id").isDouble());
        QVERIFY(post.value("change").isDouble());
        QVERIFY(post.value("created_at").isString());
        QVERIFY(post.value("md5").isString());
        QVERIFY(post.value("tags").isString());
        QVERIFY(post.value("rating").isString());
        QCOMPARE(post.value("source").toString(), QString("https://example.com/"));
        QCOMPARE(post.value("has_notes").toString(), QString("false"));
        QVERIFY(!post.contains("score"));     // score=""
        QVERIFY(!post.contains("parent_id")); // parent_id=""
        // TBIB's file names are not the md5.
        const auto posts = gelbooru::normalizePosts(json, profile("tbib.org"));
        QVERIFY(!posts.first().fileUrl.path().contains(posts.first().md5));
        QVERIFY(!posts.first().json.contains("score"));
    }

    void createdAtGivesTheSamePostedAtAsGelbooru()
    {
        const QByteArray xml = "<posts count=\"1\"><post id=\"1\" width=\"2\" height=\"3\" "
                               "rating=\"q\" md5=\"5d41402abc4b2a76b9719d911017c592\""
                               " created_at=\"Thu Dec 17 21:56:59 +0100 2026\" "
                               "file_url=\"https://api-cdn.rule34.xxx/images/1/a.png\"/></posts>";
        const auto xmlPosts = gelbooru::normalizePosts(convert(xml), profile("rule34.xxx"));
        const QJsonObject gelbooruJson{
            {"post", QJsonArray{QJsonObject{
                         {"id", 1},
                         {"created_at", "Thu Dec 17 14:56:59 -0600 2026"},
                         {"file_url", "https://img3.gelbooru.com/images/aa/bb/a.png"}}}}};
        const auto jsonPosts = gelbooru::normalizePosts(gelbooruJson);
        QCOMPARE(xmlPosts.first().json.value("postedAt").toInteger(), qint64(1797541019000));
        QCOMPARE(jsonPosts.first().json.value("postedAt").toInteger(), qint64(1797541019000));
    }

    void escapedAndEmptyAttributes()
    {
        const QByteArray xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><posts count=\"1\" "
                               "offset=\"0\"><post id=\"7\" tags=\"&amp;#039;quote a&amp;amp;b\" "
                               "score=\"\" parent_id=\"\" rating=\"s\" width=\"10\" height=\"20\" "
                               "file_url=\"https://safebooru.org/images/1/a.png\"/></posts>";
        const QJsonObject json = convert(xml);
        const QJsonObject raw = json.value("post").toArray().first().toObject();
        QVERIFY(!raw.contains("score"));
        QVERIFY(!raw.contains("parent_id"));
        const auto posts = gelbooru::normalizePosts(json, profile("safebooru.org"));
        QCOMPARE(posts.size(), 1);
        const gelbooru::Post &p = posts.first();
        QCOMPARE(p.json.value("tags").toArray(), QJsonArray({"'quote", "a&b"}));
        QVERIFY(!p.json.contains("score"));
        QCOMPARE(p.json.value("rating").toString(), QString("sensitive"));
        QCOMPARE(p.id, QString("7"));
        QCOMPARE(p.md5, QString());
    }

    void realisticEntitiesInFixture()
    {
        const auto posts = gelbooru::normalizePosts(
            convert(fixture("boorus/safebooru.org/posts.xml")), profile("safebooru.org"));
        const QJsonArray tags = posts.first().json.value("tags").toArray();
        QVERIFY(tags.contains("artist's_pick"));
        QVERIFY(tags.contains("rock&roll"));
    }

    void tags_data()
    {
        QTest::addColumn<QString>("booru");
        QTest::addColumn<qint64>("count");
        QTest::newRow("safebooru.org") << "safebooru.org" << qint64(10088);
        QTest::newRow("tbib.org") << "tbib.org" << qint64(17145);
        QTest::newRow("xbooru.com") << "xbooru.com" << qint64(53);
        QTest::newRow("hypnohub.net (none)") << "hypnohub.net" << qint64(-1);
    }
    void tags()
    {
        QFETCH(QString, booru);
        QFETCH(qint64, count);
        const QJsonObject json = convert(fixture("boorus/" + booru + "/tags.xml"));
        QVERIFY(json.value("tag").isArray());
        const auto tags = gelbooru::normalizeTags(json);
        if (count < 0) {
            QVERIFY(tags.isEmpty());
            return;
        }
        QCOMPARE(tags.size(), 1);
        QCOMPARE(tags.first().name, QString("landscape"));
        QCOMPARE(tags.first().category, QString("general"));
        QCOMPARE(tags.first().count, count);
    }

    void emptyReplies_data()
    {
        QTest::addColumn<QString>("booru");
        for (const char *b : {"safebooru.org", "tbib.org", "xbooru.com", "hypnohub.net"})
            QTest::newRow(b) << b;
    }
    void emptyReplies()
    {
        QFETCH(QString, booru);
        const QJsonObject json = convert(fixture("boorus/" + booru + "/empty.xml"));
        QCOMPARE(json.value("@attributes").toObject().value("count").toInteger(), 0);
        QVERIFY(gelbooru::normalizePosts(json, profile(booru)).isEmpty());
        QCOMPARE(gelbooru::totalCount(json), std::optional<qint64>(0));
    }

    void totalCount_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<std::optional<qint64>>("total");
        const auto count = [](const QByteArray &value, const QByteArray &rest = {}) {
            return R"({"@attributes":{"count":)" + value + "}" + rest + "}";
        };
        const std::optional<qint64> none;
        QTest::newRow("some") << count("45") << std::optional<qint64>(45);
        QTest::newRow("text") << count(R"("45")") << std::optional<qint64>(45);
        QTest::newRow("zero") << count("0") << std::optional<qint64>(0);
        QTest::newRow("zero as text") << count(R"("0")") << std::optional<qint64>(0);
        QTest::newRow("zero, empty list") << count("0", R"(,"post":[])") << std::optional<qint64>(0);
        // The reply contradicts itself: the count is not known.
        QTest::newRow("zero with a post") << count("0", R"(,"post":[{"id":1}])") << none;
        QTest::newRow("zero with a bare post") << count("0", R"(,"post":{"id":1})") << none;
        QTest::newRow("zero with a favorite")
            << count("0", R"(,"favorite":[{"favorite":"1"}])") << none;
        QTest::newRow("no attributes") << QByteArray(R"({"post":[]})") << none;
        QTest::newRow("no count") << QByteArray(R"({"@attributes":{"limit":1}})") << none;
        QTest::newRow("null") << count("null") << none;
        QTest::newRow("empty text") << count(R"("")") << none;
        QTest::newRow("words") << count(R"("many")") << none;
        QTest::newRow("negative") << count("-1") << none;
        QTest::newRow("fraction") << count("0.5") << none;
        QTest::newRow("not a number") << count(R"("nan")") << none;
        QTest::newRow("infinite") << count(R"("inf")") << none;
        QTest::newRow("too large") << count("1e300") << none;
        QTest::newRow("array") << QByteArray("[]") << none;
    }
    void totalCount()
    {
        QFETCH(QByteArray, body);
        QFETCH(std::optional<qint64>, total);
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        QVERIFY(!doc.isNull());
        QCOMPARE(gelbooru::totalCount(doc.isArray() ? QJsonValue(doc.array())
                                                    : QJsonValue(doc.object())),
                 total);
    }

    void errorsAreAuth()
    {
        bool auth = false;
        QVERIFY(!dapiXmlToJson(fixture("boorus/rule34.xxx/error.xml"), &auth));
        QVERIFY(auth);
        auth = false;
        QVERIFY(!dapiXmlToJson("<error>Invalid API key: Authentication failed</error>", &auth));
        QVERIFY(auth);
    }

    void otherRepliesAreNotPostsAndNotAuth_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("other error") << QByteArray("<error>Search down for maintenance</error>");
        QTest::newRow("html") << QByteArray(
            "<!DOCTYPE html><html><body>Login required</body></html>");
        QTest::newRow("broken") << QByteArray("<posts count=\"1\"><post id=\"1\"");
        QTest::newRow("json") << QByteArray("{\"post\":[]}");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("other root") << QByteArray("<response success=\"false\" reason=\"x\"/>");
    }
    void otherRepliesAreNotPostsAndNotAuth()
    {
        QFETCH(QByteArray, body);
        bool auth = true;
        QVERIFY(!dapiXmlToJson(body, &auth));
        QVERIFY(!auth);
    }

    void foreignMediaHostIsDropped()
    {
        const QByteArray xml =
            "<posts count=\"1\"><post id=\"1\" width=\"2\" height=\"3\" rating=\"s\""
            " file_url=\"https://img3.gelbooru.com/images/aa/bb/x.png\""
            " sample_url=\"https://tbib.org.evil.com/samples/1/sample_x.jpg\""
            " preview_url=\"https://tbib.org/thumbnails/1/thumbnail_x.jpg?123\"/></posts>";
        const auto posts = gelbooru::normalizePosts(convert(xml), profile("tbib.org"));
        QCOMPARE(posts.size(), 1);
        QVERIFY(posts.first().fileUrl.isEmpty());
        QVERIFY(posts.first().sampleUrl.isEmpty());
        QCOMPARE(posts.first().previewUrl, QUrl("https://tbib.org/thumbnails/1/thumbnail_x.jpg"));
    }

    void onlyHttpsWithoutPortOnOtherBoorus_data()
    {
        QTest::addColumn<QString>("url");
        QTest::newRow("http") << "http://tbib.org/images/1/x.png";
        QTest::newRow("port") << "https://tbib.org:8443/images/1/x.png";
        QTest::newRow("protocol-relative") << "//tbib.org/images/1/x.png";
        QTest::newRow("relative") << "/images/1/x.png";
        QTest::newRow("ftp") << "ftp://tbib.org/images/1/x.png";
    }
    void onlyHttpsWithoutPortOnOtherBoorus()
    {
        QFETCH(QString, url);
        const QJsonObject json{{"post", QJsonArray{QJsonObject{{"id", 1},
                                                               {"file_url", url},
                                                               {"sample_url", url},
                                                               {"preview_url", url}}}}};
        const auto posts = gelbooru::normalizePosts(json, profile("tbib.org"));
        QCOMPARE(posts.size(), 1);
        QVERIFY(posts.first().fileUrl.isEmpty());
        QVERIFY(posts.first().sampleUrl.isEmpty());
        QVERIFY(posts.first().previewUrl.isEmpty());
    }

    void foreignPreviewFallsBackToFile()
    {
        const QJsonObject json{
            {"post", QJsonArray{QJsonObject{
                         {"id", 1},
                         {"file_url", "https://tbib.org/images/1/x.png"},
                         {"preview_url", "https://img3.gelbooru.com/thumbnails/aa/bb/x.jpg"}}}}};
        const auto posts = gelbooru::normalizePosts(json, profile("tbib.org"));
        QCOMPARE(posts.first().previewUrl, QUrl("https://tbib.org/images/1/x.png"));
    }

    // The id becomes part of the post key (`tbib.org:5`): anything but a positive integer is
    // dropped on other boorus.
    void badIdsAreDroppedOnOtherBoorus()
    {
        QJsonArray raw;
        for (const QJsonValue &id :
             {QJsonValue("evil.com:5"), QJsonValue("0"), QJsonValue("-3"), QJsonValue("05"),
              QJsonValue("+5"), QJsonValue("5 "), QJsonValue(""), QJsonValue(1.5), QJsonValue(),
              QJsonValue("99999999999999999999"), QJsonValue("12"), QJsonValue(13)})
            raw.append(QJsonObject{{"id", id}, {"file_url", "https://tbib.org/images/1/x.png"}});
        const QJsonObject json{{"post", raw}};
        const auto posts = gelbooru::normalizePosts(json, profile("tbib.org"));
        QCOMPARE(posts.size(), 2);
        QCOMPARE(posts.at(0).id, QString("12"));
        QCOMPARE(posts.at(1).id, QString("13"));
        // Gelbooru keeps what it always did.
        QCOMPARE(gelbooru::normalizePosts(json).size(), raw.size());
    }

    void subdomainMediaAndQueriesOnOtherBoorus()
    {
        const QByteArray xml =
            "<posts count=\"1\"><post id=\"1\" width=\"2\" height=\"3\" rating=\"e\""
            " file_url=\"https://api-cdn-mp4.rule34.xxx/images/16384/x.mp4?12000100\""
            " sample_url=\"https://api-cdn-mp4.rule34.xxx/images/16384/x.mp4\""
            " preview_url=\"https://api-cdn.rule34.xxx/thumbnails/16384/thumbnail_x.jpg\"/></"
            "posts>";
        const auto posts = gelbooru::normalizePosts(convert(xml), profile("rule34.xxx"));
        const gelbooru::Post &p = posts.first();
        QCOMPARE(p.fileUrl, QUrl("https://api-cdn-mp4.rule34.xxx/images/16384/x.mp4"));
        QVERIFY(p.sampleUrl.isEmpty()); // same as the file once the query is gone
        QCOMPARE(p.json.value("kind").toString(), QString("video"));
        QCOMPARE(p.json.value("rating").toString(), QString("explicit"));
    }

    void gelbooruPostsKeepTheirShape()
    {
        const QJsonObject json{
            {"post", QJsonArray{QJsonObject{
                         {"id", 5},
                         {"rating", "general"},
                         {"md5", "0a1b2c3d4e5f60718293a4b5c6d7e8f9"},
                         {"file_url", "https://img3.gelbooru.com/images/0a/1b/x.png?5"}}}}};
        const auto posts = gelbooru::normalizePosts(json);
        QCOMPARE(posts.first().md5, QString("0a1b2c3d4e5f60718293a4b5c6d7e8f9"));
        QCOMPARE(posts.first().fileUrl, QUrl("https://img3.gelbooru.com/images/0a/1b/x.png?5"));
        QCOMPARE(posts.first().json.value("rating").toString(), QString("general"));
        QVERIFY(!posts.first().json.contains("md5"));
    }
};

QTEST_APPLESS_MAIN(TstDapiXml)
#include "tst_dapixml.moc"
