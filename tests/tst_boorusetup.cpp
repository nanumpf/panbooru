// Adding a booru by its address (backend/source/boorusetup.h): the probe, what it measures, what
// it refuses, and that the fetcher's destinations and the secret store are left as they were
// whenever it fails. Every site is a local fake server; nothing goes to the network.

#include "backend/net/destinationpolicy.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backend/source/boorusetup.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/sourceservice.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"

#include <QBuffer>
#include <QImage>
#include <QImageWriter>
#include <QtEndian>
#include <QUrlQuery>
#include <QtTest>

using namespace panbooru;
using namespace panbooru::backend;

namespace
{

// Placeholder values only; never real credentials.
const QString kUser = QStringLiteral("uid5151");
const QString kKey = QStringLiteral("KEYPROBE0a1b2c3d");

QByteArray pngIcon(int size)
{
    QImage image(size, size, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return out;
}

quint32 crc32(const QByteArray &data)
{
    quint32 c = 0xffffffffu;
    for (const char byte : data) {
        c ^= quint8(byte);
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/// A valid PNG whose header claims `side` x `side` pixels (its data is for 8 x 8).
QByteArray pngClaiming(quint32 side)
{
    QByteArray png = pngIcon(8);
    // Signature (8), IHDR length (4), "IHDR" (4), width, height; the CRC covers type and data.
    qToBigEndian(side, png.data() + 16);
    qToBigEndian(side, png.data() + 20);
    qToBigEndian(crc32(png.mid(12, 17)), png.data() + 29);
    return png;
}

QByteArray icoIcon(int size)
{
    QImage image(size, size, QImage::Format_ARGB32);
    image.fill(Qt::green);
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "ico");
    return writer.write(image) ? out : QByteArray();
}

/// An ICO with one entry holding `data`, its directory saying 32 x 32; `offset` overrides where
/// the entry says its data is.
QByteArray icoHolding(const QByteArray &data, std::optional<quint32> offset = std::nullopt)
{
    QByteArray out(22, '\0');
    qToLittleEndian<quint16>(1, out.data() + 2); // type: icon
    qToLittleEndian<quint16>(1, out.data() + 4); // one entry
    out[6] = 32;                                   // width
    out[7] = 32;                                   // height
    qToLittleEndian<quint16>(1, out.data() + 10);  // planes
    qToLittleEndian<quint16>(32, out.data() + 12); // bits per pixel
    qToLittleEndian<quint32>(quint32(data.size()), out.data() + 14);
    qToLittleEndian<quint32>(offset.value_or(22), out.data() + 18);
    return out + data;
}

/// A real PNG of `side` x `side` pixels, small on the wire (one bit per pixel, one colour).
QByteArray hugePng(int side)
{
    QImage image(side, side, QImage::Format_Mono);
    image.fill(0);
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return out;
}

FakeResponse xml(const QByteArray &body)
{
    FakeResponse r;
    r.status = 200;
    r.add("Content-Type", "text/xml");
    r.body = body;
    return r;
}

QByteArray post(qint64 id, const QString &rating, const QString &tags)
{
    return QStringLiteral("<post id=\"%1\" rating=\"%2\" tags=\" %3 \" md5=\"%4\" "
                          "file_url=\"https://x/images/1/a.jpg\" width=\"10\" height=\"10\"/>")
        .arg(id)
        .arg(rating, tags, QString::number(id).repeated(32).left(32))
        .toUtf8();
}

QByteArray posts(qint64 count, const QList<QByteArray> &items = {})
{
    QByteArray out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><posts count=\"" +
                     QByteArray::number(count) + "\" offset=\"0\">";
    for (const QByteArray &p : items)
        out += p;
    return out + "</posts>";
}

/// A Gelbooru-engine site. Its answers follow the fields; every request is kept.
struct FakeBooru {
    qint64 countA = 40, countB = 30; ///< `tags=sky`, `tags=tree`
    qint64 parens = 60;              ///< `( sky ~ tree )`
    qint64 braces = 0;               ///< `{sky ~ tree}`
    bool general = true;             ///< `rating:general` has posts
    bool generalAsQ = false;         ///< its XML writes General as `q`; `json=1` names it
    int jsonStatus = 200;            ///< status of a `json=1` reply
    bool jsonNamesGeneral = true;    ///< false: `json=1` says `questionable` too
    bool needsKey = false;           ///< answers <error> without kUser/kKey
    QByteArray postsBody;            ///< replaces the 20 posts when set
    int postsStatus = 200;           ///< the 20 posts' status, `postsBody` its body
    bool holdPosts = false;          ///< the 20 posts wait for the server's `release`
    int postsDelayMs = 0;
    int countStatus = 200; ///< `tags=sky`
    FakeResponse icon = iconResponse(pngIcon(64));

    static FakeResponse iconResponse(const QByteArray &body)
    {
        FakeResponse r;
        r.status = 200;
        r.add("Content-Type", "image/x-icon");
        r.body = body;
        return r;
    }

    FakeResponse answer(const FakeRequest &request) const
    {
        if (request.target.startsWith("/favicon.ico"))
            return icon;
        const QUrlQuery q(
            QString::fromLatin1(request.target.mid(request.target.indexOf('?') + 1)));
        // Any key it gets must be the right one; without one it answers only when it needs none.
        const bool keyed = q.hasQueryItem("api_key");
        const bool rightKey =
            q.queryItemValue("user_id") == kUser && q.queryItemValue("api_key") == kKey;
        if ((keyed && !rightKey) || (needsKey && !keyed))
            return xml("<?xml version=\"1.0\" encoding=\"UTF-8\"?><error>Missing "
                       "authentication. Go to the site for more information</error>");
        const QString tags = q.queryItemValue("tags", QUrl::FullyDecoded);
        if (q.hasQueryItem("json")) {
            FakeResponse r;
            r.status = jsonStatus;
            r.add("Content-Type", "application/json");
            // Post 2 is General, post 3 Questionable; post 4 is not in the XML page.
            r.body = !generalAsQ ? "[]"
                     : jsonNamesGeneral ? "[{\"id\":2,\"rating\":\"general\"},"
                                          "{\"id\":3,\"rating\":\"questionable\"},"
                                          "{\"id\":4,\"rating\":\"general\"}]"
                                        : "[{\"id\":2,\"rating\":\"questionable\"}]";
            return r;
        }
        if (tags.isEmpty()) {
            FakeResponse r = xml(postsBody.isEmpty()
                                     ? posts(500, {post(1, "s", "sky cloud"),
                                                   post(2, generalAsQ ? "q" : "g", "tree"),
                                                   post(3, "q", "sky tree")})
                                     : postsBody);
            r.status = postsStatus;
            r.delayMs = postsDelayMs;
            r.hold = holdPosts;
            return r;
        }
        const auto some = [](qint64 count) {
            return count ? QList<QByteArray>{post(1, "s", "sky")} : QList<QByteArray>{};
        };
        if (tags == "sky") {
            FakeResponse r = xml(posts(countA, some(countA)));
            r.status = countStatus;
            return r;
        }
        if (tags == "tree")
            return xml(posts(countB, some(countB)));
        if (tags == "( sky ~ tree )")
            return xml(posts(parens, some(parens)));
        if (tags == "{sky ~ tree}")
            return xml(posts(braces, some(braces)));
        if (tags == "rating:general")
            return xml(general ? posts(9, {post(2, generalAsQ ? "q" : "g", "tree")}) : posts(0));
        return xml(posts(0));
    }
};

QStringList tagsAsked(const FakeHttpServer &server)
{
    QStringList out;
    for (const FakeRequest &r : server.requests()) {
        const QUrlQuery q(QString::fromLatin1(r.target.mid(r.target.indexOf('?') + 1)));
        if (r.target.startsWith("/index.php"))
            out << q.queryItemValue("tags", QUrl::FullyDecoded);
    }
    return out;
}

/// A backend whose fetcher sends `hosts` to one fake site.
struct Setup {
    TestBackend tb;
    FakeBooru site;
    FakeHttpServer server{[this](const FakeRequest &r) { return site.answer(r); }};

    explicit Setup(const QStringList &hosts)
    {
        auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        fetcher->setBackoff(1, 1); // a 5xx doesn't hold up the next probe
        for (const QString &host : hosts)
            fetcher->setTestHostOverride(host, QUrl(server.baseUrl()));
    }
    Result add(const QString &address, const QString &userId = {}, const QString &apiKey = {})
    {
        return tb.run(&BooruSetup::add, address, userId, apiKey);
    }
    BooruRegistry *registry() const { return tb.svc<BooruRegistry>(); }
    std::optional<BooruRegistry::Entry> entry(const QString &id) const
    {
        for (const BooruRegistry::Entry &e : registry()->entries())
            if (e.profile.id == id)
                return e;
        return std::nullopt;
    }
    QString secret(const QString &key) const { return tb.backend->secrets().get(key); }
    /// Asks `profile`'s API host for posts directly: refused by the fetcher unless the host is
    /// among its destinations.
    UpstreamResult askDirectly(const core::BooruProfile &profile)
    {
        GelbooruClient client(*tb.backend, profile);
        std::optional<UpstreamResult> out;
        const Credentials none;
        client.requestXml({{"s", "post"}, {"q", "index"}}, &client,
                          [&](UpstreamResult u) { out = std::move(u); }, &none);
        QDeadlineTimer deadline(10000);
        while (!out && !deadline.hasExpired())
            QCoreApplication::processEvents(
                QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
        return out.value_or(UpstreamResult{});
    }
};

core::BooruProfile knownBooru(const QString &id)
{
    for (const core::BooruProfile &p : core::knownBoorus())
        if (p.id == id)
            return p;
    qFatal("unknown booru %s", qPrintable(id));
}

core::BooruProfile unknownProfile(const QString &host)
{
    core::BooruProfile p;
    p.id = p.name = p.siteHost = p.apiHost = host;
    return p;
}

} // namespace

class TstBooruSetup : public QObject
{
    Q_OBJECT

private slots:
    void addsKnownSiteWithoutKey()
    {
        Setup s({"safebooru.org"});
        const Result r = s.add("HTTP://WWW.Safebooru.org/index.php?page=post&s=list");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(r.data.toObject().value("id").toString(), QString("safebooru.org"));
        const auto e = s.entry("safebooru.org");
        QVERIFY(e);
        QCOMPARE(e->profile.name, QString("Safebooru")); // from the table of known sites
        QCOMPARE(e->profile.apiHost, QString("safebooru.org"));
        QVERIFY(e->profile.xml);
        QCOMPARE(int(e->profile.orStyle), int(core::OrStyle::Parens));
        QVERIFY(e->profile.hasGeneral);
        QVERIFY(!e->profile.needsKey);
        QVERIFY(e->enabled);
        QVERIFY(!e->isDefault);
        // The icon: a 32 px PNG made from the favicon, never the download itself.
        QImage icon;
        QVERIFY(icon.loadFromData(e->iconPng, "PNG"));
        QCOMPARE(icon.size(), QSize(32, 32));
        QVERIFY(e->iconPng != pngIcon(64));
        // Nothing typed, nothing stored.
        const BooruSecretKeys keys = secretKeys("safebooru.org");
        QVERIFY(s.secret(keys.userId).isEmpty());
        QVERIFY(s.secret(keys.apiKey).isEmpty());
        // posts, sky, tree, ( sky ~ tree ), rating:general, and the icon.
        QCOMPARE(tagsAsked(s.server),
                 (QStringList{"", "sky", "tree", "( sky ~ tree )", "rating:general"}));
        QCOMPARE(s.server.requests().size(), 6);
        // The posts were asked for without a key.
        QVERIFY(!s.server.requests().first().target.contains("api_key"));
    }

    void aKeyGivenToAnOpenSiteIsStored()
    {
        Setup s({"safebooru.org"});
        const Result r = s.add("safebooru.org", kUser, kKey);
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(!s.entry("safebooru.org")->profile.needsKey);
        const BooruSecretKeys keys = secretKeys("safebooru.org");
        QCOMPARE(s.secret(keys.userId), kUser);
        QCOMPARE(s.secret(keys.apiKey), kKey);
        QCOMPARE(s.secret(keys.validated), QString("1")); // the site accepted it
        // Asked without the key first, then for one post with it.
        const QList<FakeRequest> &asked = s.server.requests();
        QVERIFY(!asked.at(0).target.contains("api_key"));
        QVERIFY(asked.at(1).target.contains("limit=1"));
        QVERIFY(asked.at(1).target.contains("api_key"));
        QCOMPARE(tagsAsked(s.server),
                 (QStringList{"", "", "sky", "tree", "( sky ~ tree )", "rating:general"}));
    }

    void aRejectedKeyFailsTheAdd()
    {
        Setup s({"safebooru.org"});
        const Result r = s.add("safebooru.org", kUser, "WRONGKEY");
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QCOMPARE(r.message, QString("Safebooru rejected the user id and API key"));
        QVERIFY(!s.entry("safebooru.org"));
        const BooruSecretKeys keys = secretKeys("safebooru.org");
        QVERIFY(s.secret(keys.userId).isEmpty());
        QVERIFY(s.secret(keys.apiKey).isEmpty());
        QCOMPARE(s.server.requests().size(), 2);
    }

    void findsOrStyle_data()
    {
        QTest::addColumn<qint64>("parens");
        QTest::addColumn<qint64>("braces");
        QTest::addColumn<int>("style");
        QTest::addColumn<QStringList>("asked");
        const QStringList parensOnly{"", "sky", "tree", "( sky ~ tree )", "rating:general"};
        const QStringList both{"",           "sky",           "tree",
                               "( sky ~ tree )", "{sky ~ tree}", "rating:general"};
        const int none = int(core::OrStyle::None);
        QTest::newRow("parens works") << qint64(60) << qint64(0) << int(core::OrStyle::Parens)
                                      << parensOnly;
        QTest::newRow("braces works") << qint64(0) << qint64(55) << int(core::OrStyle::Braces)
                                      << both;
        QTest::newRow("neither") << qint64(0) << qint64(0) << none << both;
        // The site reads only the first tag of the group: exactly the first tag's count.
        QTest::newRow("only the first tag") << qint64(40) << qint64(40) << none << both;
        // Fewer than the larger tag alone: an AND, not an OR.
        QTest::newRow("parens below a tag") << qint64(35) << qint64(0) << none << both;
        // More than both together: the site ignored the group.
        QTest::newRow("parens above the sum") << qint64(500) << qint64(0) << none << both;
    }
    void findsOrStyle()
    {
        QFETCH(qint64, parens);
        QFETCH(qint64, braces);
        QFETCH(int, style);
        QFETCH(QStringList, asked);
        Setup s({"mybooru.net"});
        s.site.parens = parens;
        s.site.braces = braces;
        const Result r = s.add("https://mybooru.net/");
        QVERIFY2(r.ok, qPrintable(r.message));
        const auto e = s.entry("mybooru.net");
        QVERIFY(e);
        QCOMPARE(e->profile.name, QString("mybooru.net"));
        QCOMPARE(e->profile.apiHost, QString("mybooru.net"));
        QCOMPARE(int(e->profile.orStyle), style);
        QCOMPARE(tagsAsked(s.server), asked);
    }

    void withoutTwoTagsThereIsNoOr()
    {
        Setup s({"mybooru.net"});
        // The second post has every tag of the first: no tag of the first is missing there.
        s.site.postsBody = posts(2, {post(1, "g", "sky"), post(2, "g", "sky tree")});
        const Result r = s.add("mybooru.net");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(int(s.entry("mybooru.net")->profile.orStyle), int(core::OrStyle::None));
        QCOMPARE(tagsAsked(s.server), (QStringList{"", "rating:general"}));
    }

    void findsGeneral_data()
    {
        QTest::addColumn<bool>("general");
        QTest::newRow("has general") << true;
        QTest::newRow("no general") << false;
    }
    void findsGeneral()
    {
        QFETCH(bool, general);
        // The table says HypnoHub has no General; what the site answers wins.
        Setup s({"hypnohub.net"});
        s.site.general = general;
        const Result r = s.add("hypnohub.net");
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(s.entry("hypnohub.net")->profile.hasGeneral, general);
        QCOMPARE(s.entry("hypnohub.net")->profile.name, QString("HypnoHub"));
    }

    /// safebooru.org and tbib.org: the XML writes General as `q`, the JSON names it.
    void findsGeneralWrittenAsQ()
    {
        Setup s({"mybooru.net"});
        s.site.generalAsQ = true;
        const Result r = s.add("mybooru.net");
        QVERIFY2(r.ok, qPrintable(r.message));
        const core::BooruProfile profile = s.entry("mybooru.net")->profile;
        QVERIFY(profile.hasGeneral);
        QVERIFY(profile.jsonRatings);

        // A page then carries the JSON's rating for its `q` posts, and only for those.
        const UpstreamResult page = s.askDirectly(profile);
        QVERIFY(page.ok);
        QStringList ratings;
        for (const gelbooru::Post &p : gelbooru::normalizePosts(page.json, profile))
            ratings << p.id + QLatin1Char(' ') + p.json.value("rating").toString();
        QCOMPARE(ratings, (QStringList{"1 sensitive", "2 general", "3 questionable"}));

        // Without the JSON answer the page fails: a `q` is never guessed.
        s.site.jsonStatus = 500;
        QVERIFY(!s.askDirectly(profile).ok);
    }

    void qForGeneralWithoutJsonIsNotGeneral()
    {
        Setup s({"mybooru.net"});
        s.site.generalAsQ = true;
        s.site.jsonNamesGeneral = false;
        const Result r = s.add("mybooru.net");
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(!s.entry("mybooru.net")->profile.hasGeneral);
        QVERIFY(!s.entry("mybooru.net")->profile.jsonRatings);
    }

    void asksForKey_data()
    {
        QTest::addColumn<QString>("userId");
        QTest::addColumn<QString>("apiKey");
        QTest::newRow("no key") << QString() << QString();
        QTest::newRow("wrong key") << kUser << QString("WRONGKEY");
    }
    void asksForKey()
    {
        QFETCH(QString, userId);
        QFETCH(QString, apiKey);
        Setup s({"api.rule34.xxx", "rule34.xxx"});
        s.site.needsKey = true;
        const Result r = s.add("https://rule34.xxx/index.php?page=post", userId, apiKey);
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QVERIFY(apiKey.isEmpty() || !r.message.contains(apiKey));
        QVERIFY2(r.message.startsWith("Rule34.xxx"), qPrintable(r.message));
        QVERIFY(!s.entry("rule34.xxx"));
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QVERIFY(s.secret(keys.userId).isEmpty());
        QVERIFY(s.secret(keys.apiKey).isEmpty());
        QVERIFY(s.secret(keys.validated).isEmpty());
        // Only the posts were asked for (once without and, with a key typed, once with it).
        QCOMPARE(s.server.requests().size(), apiKey.isEmpty() ? 1 : 2);
        // The candidate is out of the fetcher's destinations again.
        QVERIFY(!s.askDirectly(knownBooru("rule34.xxx")).ok);
        QCOMPARE(s.server.requests().size(), apiKey.isEmpty() ? 1 : 2);
    }

    void addsWithKey()
    {
        Setup s({"api.rule34.xxx", "rule34.xxx"});
        s.site.needsKey = true;
        const Result r = s.add("rule34.xxx", kUser + " ", " " + kKey);
        QVERIFY2(r.ok, qPrintable(r.message));
        const auto e = s.entry("rule34.xxx");
        QVERIFY(e);
        QVERIFY(e->profile.needsKey);
        QCOMPARE(e->profile.apiHost, QString("api.rule34.xxx"));
        QCOMPARE(int(e->profile.orStyle), int(core::OrStyle::Parens));
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QCOMPARE(s.secret(keys.userId), kUser);
        QCOMPARE(s.secret(keys.apiKey), kKey);
        QCOMPARE(s.secret(keys.validated), QString("1"));
        QVERIFY(s.registry()->usable("rule34.xxx", false));
    }

    void refusesDuplicates()
    {
        Setup s({"safebooru.org"});
        QCOMPARE(s.add("www.gelbooru.com").code, QString("CONFLICT"));
        QCOMPARE(s.add("https://api.gelbooru.com/").code, QString("CONFLICT"));
        QCOMPARE(s.server.requests().size(), 0);
        QVERIFY(s.add("https://safebooru.org/x").ok);
        const qsizetype asked = s.server.requests().size();
        const Result again = s.add("https://safebooru.org/x");
        QCOMPARE(again.code, QString("CONFLICT"));
        QVERIFY(!again.message.isEmpty());
        QCOMPARE(s.add("img.safebooru.org").code, QString("CONFLICT"));
        QCOMPARE(s.server.requests().size(), asked);
        QCOMPARE(s.registry()->entries().size(), 2);
    }

    void refusesBadAddresses_data()
    {
        QTest::addColumn<QString>("address");
        QTest::newRow("empty") << QString();
        QTest::newRow("port") << QString("https://safebooru.org:8443/");
        QTest::newRow("ip") << QString("http://192.168.1.4/");
        QTest::newRow("no dot") << QString("localhost");
        QTest::newRow("other scheme") << QString("ftp://safebooru.org/");
    }
    void refusesBadAddresses()
    {
        QFETCH(QString, address);
        Setup s({"safebooru.org"});
        const Result r = s.add(address);
        QCOMPARE(r.code, QString("BAD_REQUEST"));
        QVERIFY(!r.message.isEmpty());
        QCOMPARE(s.server.requests().size(), 0);
    }

    void refusesHalfAKey()
    {
        Setup s({"safebooru.org"});
        QCOMPARE(s.add("safebooru.org", kUser, QString()).code, QString("BAD_REQUEST"));
        QCOMPARE(s.add("safebooru.org", QString(), kKey).code, QString("BAD_REQUEST"));
        QCOMPARE(s.server.requests().size(), 0);
    }

    void refusesOrdinaryWebsite_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("html") << QByteArray("<!DOCTYPE html><html><body>Hello</body></html>");
        QTest::newRow("json") << QByteArray(R"({"@attributes":{"count":1},"post":[{"id":1}]})");
        QTest::newRow("tags, not posts")
            << QByteArray("<tags><tag name=\"a\" count=\"1\" type=\"0\"/></tags>");
        QTest::newRow("no posts") << posts(0);
        QTest::newRow("other error") << QByteArray("<error>Search is down</error>");
        QTest::newRow("text") << QByteArray("hello");
    }
    void refusesOrdinaryWebsite()
    {
        QFETCH(QByteArray, body);
        Setup s({"example.org"});
        s.site.postsBody = body;
        const Result r = s.add("example.org");
        QCOMPARE(r.code, QString("NOT_A_BOORU"));
        QVERIFY(!r.message.isEmpty());
        QVERIFY(!s.entry("example.org"));
        QCOMPARE(s.server.requests().size(), 1);
    }

    void failureRestoresDestinations_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("code");
        QTest::newRow("not a booru") << 200 << QByteArray("<html></html>") << "NOT_A_BOORU";
        QTest::newRow("server error") << 500 << QByteArray() << "RATE_LIMITED";
        QTest::newRow("not found") << 404 << QByteArray() << "NOT_A_BOORU";
        QTest::newRow("key") << 200 << QByteArray("<error>Missing authentication.</error>")
                             << "SOURCE_AUTH_REQUIRED";
        QTest::newRow("key, 401") << 401
                                  << QByteArray("<error>Missing authentication.</error>")
                                  << "SOURCE_AUTH_REQUIRED";
        QTest::newRow("key, bare string") << 200 << QByteArray("\"Missing authentication.\"")
                                          << "SOURCE_AUTH_REQUIRED";
        // The probe's replies are capped at 1 MiB.
        QTest::newRow("reply over 1 MiB") << 200 << posts(1, {QByteArray(1100 * 1024, ' ')})
                                          << "UPSTREAM_UNAVAILABLE";
        // A web server's own 403 page is no booru asking for a key.
        QTest::newRow("html 403") << 403 << QByteArray("<html><body>Forbidden</body></html>")
                                  << "NOT_A_BOORU";
    }
    void failureRestoresDestinations()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QString, code);
        Setup s({"mybooru.net"});
        s.site.postsStatus = status;
        s.site.postsBody = body;
        const Result r = s.add("mybooru.net");
        QCOMPARE(r.code, code);
        // The probe reached the site, and once it failed the site is out of reach again.
        QCOMPARE(s.server.requests().size(), 1);
        const UpstreamResult direct = s.askDirectly(unknownProfile("mybooru.net"));
        QVERIFY(!direct.ok);
        QCOMPARE(s.server.requests().size(), 1);
        // A later probe of the same site is not refused as busy or overlapping.
        s.site.postsStatus = 200;
        s.site.postsBody.clear();
        QTest::qWait(20); // past the 1 ms backoff after a 5xx
        const Result again = s.add("mybooru.net");
        QVERIFY2(again.ok, qPrintable(again.code));
    }

    void successLeavesOnlyTheAddedBooru()
    {
        Setup s({"mybooru.net"});
        QVERIFY(s.add("mybooru.net").ok);
        const qsizetype asked = s.server.requests().size();
        // Reachable now as the stored booru.
        QVERIFY(s.askDirectly(unknownProfile("mybooru.net")).ok);
        QCOMPARE(s.server.requests().size(), asked + 1);
        QVERIFY(s.registry()->setProbe(unknownProfile("other.net")));
        QVERIFY(s.registry()->setProbe(std::nullopt));
    }

    void missingIconIsFine_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("404") << 404 << QByteArray("nope");
        QTest::newRow("not an image") << 200 << QByteArray("<html>not an icon</html>");
        QTest::newRow("too large") << 200 << QByteArray(300 * 1024, 'x');
        QTest::newRow("svg") << 200
                             << QByteArray("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" "
                                           "height=\"16\"><rect width=\"16\" height=\"16\" "
                                           "fill=\"red\"/></svg>");
        QTest::newRow("png claiming 30000 px") << 200 << pngClaiming(30000);
        QTest::newRow("png of 512 px") << 200 << pngIcon(512);
    }
    void missingIconIsFine()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        Setup s({"safebooru.org"});
        s.site.icon = FakeBooru::iconResponse(body);
        s.site.icon.status = status;
        const Result r = s.add("safebooru.org");
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(s.entry("safebooru.org")->iconPng.isEmpty());
    }

    void keyGoesOnlyToTheApiHost()
    {
        TestBackend tb;
        FakeBooru site;
        site.needsKey = true;
        FakeHttpServer api([&](const FakeRequest &r) { return site.answer(r); });
        FakeHttpServer web([&](const FakeRequest &r) { return site.answer(r); });
        auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        fetcher->setTestHostOverride("api.rule34.xxx", QUrl(api.baseUrl()));
        fetcher->setTestHostOverride("rule34.xxx", QUrl(web.baseUrl()));
        const Result r = tb.run(&BooruSetup::add, QString("rule34.xxx"), kUser, kKey);
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(api.requests().size() >= 2);
        for (const FakeRequest &req : api.requests())
            QVERIFY(req.target.startsWith("/index.php?"));
        QVERIFY(api.requests().at(1).target.contains("api_key"));
        // The site host got the favicon request alone, without the key.
        QCOMPARE(web.requests().size(), 1);
        QCOMPARE(web.requests().first().target, QByteArray("/favicon.ico"));
        QVERIFY(!web.requests().first().target.contains(kKey.toUtf8()));
        QVERIFY(!web.requests().first().target.contains(kUser.toUtf8()));
    }

    void rateLimitMidProbeStoresNothing()
    {
        Setup s({"safebooru.org"});
        s.site.countStatus = 429;
        const Result r = s.add("safebooru.org", kUser, kKey);
        QCOMPARE(r.code, QString("RATE_LIMITED"));
        QVERIFY(!s.entry("safebooru.org"));
        const BooruSecretKeys keys = secretKeys("safebooru.org");
        QVERIFY(s.secret(keys.userId).isEmpty());
        QVERIFY(s.secret(keys.apiKey).isEmpty());
        QVERIFY(!s.askDirectly(knownBooru("safebooru.org")).ok);
    }

    void stopWhileTheAddIsQueued()
    {
        Setup s({"mybooru.net"});
        auto *setup = s.tb.svc<BooruSetup>();
        bool stopped = false;
        // The registry announces the new booru just before it answers the add: stop there.
        connect(s.registry(), &BooruRegistry::changed, this, [&] {
            if (!stopped && setup->busy() && s.entry("mybooru.net")) {
                stopped = true;
                setup->stop();
            }
        });
        std::optional<Result> answer;
        setup->add("mybooru.net", {}, {}, Reply([&](const Result &r) { answer = r; }));
        QTRY_VERIFY(answer.has_value());
        QVERIFY(stopped);
        QVERIFY(!answer->ok);
        // Told it failed, so it is taken out again.
        QTRY_VERIFY(!s.entry("mybooru.net"));
        disconnect(s.registry(), nullptr, this, nullptr);
    }

    void refusesAnSvgQtCouldDecode()
    {
        const QByteArray svg("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" "
                             "height=\"16\"><rect width=\"16\" height=\"16\" fill=\"red\"/></svg>");
        if (QImage::fromData(svg).isNull())
            QSKIP("no SVG image plugin: nothing to refuse");
        Setup s({"safebooru.org"});
        s.site.icon = FakeBooru::iconResponse(svg);
        QVERIFY(s.add("safebooru.org").ok);
        QVERIFY(s.entry("safebooru.org")->iconPng.isEmpty());
    }

    void decodesAnIco()
    {
        const QByteArray ico = icoIcon(48);
        if (ico.isEmpty())
            QSKIP("no ICO writer in this Qt");
        Setup s({"safebooru.org"});
        s.site.icon = FakeBooru::iconResponse(ico);
        QVERIFY(s.add("safebooru.org").ok);
        QImage icon;
        QVERIFY(icon.loadFromData(s.entry("safebooru.org")->iconPng, "PNG"));
        QCOMPARE(icon.size(), QSize(32, 32));
        QCOMPARE(icon.pixelColor(16, 16), QColor(Qt::green));
    }

    void icoEntriesAreCheckedByTheirOwnData()
    {
        // A directory that says 32 x 32 around a 6000 px PNG: never decoded.
        const QByteArray big = hugePng(6000);
        QVERIFY(big.size() < 256 * 1024);
        QVERIFY(booruIconPng(icoHolding(big)).isEmpty());
        // A small PNG inside an ICO works.
        QImage small;
        QVERIFY(small.loadFromData(booruIconPng(icoHolding(pngIcon(48))), "PNG"));
        QCOMPARE(small.size(), QSize(32, 32));
        // Truncated, or pointing outside the data: no icon, no crash.
        const QByteArray whole = icoHolding(pngIcon(48));
        for (const qsizetype cut : {qsizetype(3), qsizetype(10), qsizetype(30), whole.size() - 1})
            QVERIFY(booruIconPng(whole.left(cut)).isEmpty());
        QVERIFY(booruIconPng(icoHolding(pngIcon(48), 1000000)).isEmpty());
        QVERIFY(booruIconPng(icoHolding(pngIcon(48), 0xfffffff0u)).isEmpty());
        QVERIFY(booruIconPng(icoHolding(pngIcon(48), 2)).isEmpty()); // inside the directory
        // A PNG entry whose IHDR claims more than 256 px.
        QVERIFY(booruIconPng(icoHolding(pngClaiming(30000))).isEmpty());
    }

    void icoWithLargePngGivesNoIcon()
    {
        Setup s({"safebooru.org"});
        s.site.icon = FakeBooru::iconResponse(icoHolding(hugePng(6000)));
        QVERIFY(s.add("safebooru.org").ok);
        QVERIFY(s.entry("safebooru.org")->iconPng.isEmpty());
    }

    void icoWithSmallPngWorks()
    {
        Setup s({"safebooru.org"});
        s.site.icon = FakeBooru::iconResponse(icoHolding(pngIcon(48)));
        QVERIFY(s.add("safebooru.org").ok);
        QImage icon;
        QVERIFY(icon.loadFromData(s.entry("safebooru.org")->iconPng, "PNG"));
        QCOMPARE(icon.size(), QSize(32, 32));
    }

    void oneProbeAtATime()
    {
        Setup s({"safebooru.org", "mybooru.net"});
        auto *setup = s.tb.svc<BooruSetup>();
        std::optional<Result> first;
        setup->add("safebooru.org", {}, {}, Reply([&](const Result &r) { first = r; }));
        const Result second = s.add("mybooru.net");
        QCOMPARE(second.code, QString("CONFLICT"));
        QDeadlineTimer deadline(10000);
        while (!first && !deadline.hasExpired())
            QCoreApplication::processEvents(
                QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
        QVERIFY(first && first->ok);
        QVERIFY(s.add("mybooru.net").ok);
    }

    void stopClearsTheProbe()
    {
        Setup s({"mybooru.net"});
        s.site.postsDelayMs = 300;
        std::optional<Result> answer;
        auto *setup = s.tb.svc<BooruSetup>();
        setup->add("mybooru.net", {}, {}, Reply([&](const Result &r) { answer = r; }));
        QTRY_COMPARE(s.server.requests().size(), 1); // the probe is out
        QVERIFY(setup->busy());
        setup->stop();
        QVERIFY(answer && !answer->ok);
        QVERIFY(!setup->busy());
        // Out of reach again; the late reply changes nothing.
        QVERIFY(!s.askDirectly(unknownProfile("mybooru.net")).ok);
        QTest::qWait(400); // the posts arrive
        QVERIFY(!s.entry("mybooru.net"));
        QCOMPARE(s.server.requests().size(), 1);
    }

    void keyThatCannotBeStoredUndoesTheAdd()
    {
        // A store that refuses this booru's keys.
        struct RefusingStore : FileSecretStore {
            using FileSecretStore::FileSecretStore;
            bool set(const QString &k, const QString &v) override
            {
                return !k.startsWith(QLatin1String("booru.")) && FileSecretStore::set(k, v);
            }
        };
        QTemporaryDir dir;
        Backend backend(DataPaths{dir.path() + "/data", dir.path() + "/cache"},
                        std::make_unique<RefusingStore>(dir.path() + "/s.json"));
        QString err;
        QVERIFY2(backend.open(&err), qPrintable(err));
        waitForBoorus(backend);
        FakeBooru site;
        FakeHttpServer server([&](const FakeRequest &r) { return site.answer(r); });
        qobject_cast<GelbooruFetcher *>(backend.fetcher())
            ->setTestHostOverride("safebooru.org", QUrl(server.baseUrl()));
        const Result r = runOn(backend, &BooruSetup::add, QString("safebooru.org"), kUser, kKey);
        QCOMPARE(r.code, QString("SECRET_UNAVAILABLE"));
        QVERIFY(!r.message.contains(kKey));
        const auto entries = backend.service<BooruRegistry>()->entries();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().profile.id, QString("gelbooru"));
    }

    void validatesAnotherBoorusKey()
    {
        Setup s({"api.rule34.xxx", "rule34.xxx"});
        s.site.needsKey = true;
        QVERIFY(s.add("rule34.xxx", kUser, kKey).ok);
        QSignalSpy changed(s.registry(), &BooruRegistry::changed);
        // A wrong key is refused and the stored one stays.
        Result r = s.tb.run(&SourceService::validateSettingsOn, QString("rule34.xxx"), kUser,
                            QString("WRONGKEY"));
        QCOMPARE(r.code, QString("SOURCE_AUTH_REQUIRED"));
        QVERIFY2(r.message.startsWith("Rule34.xxx"), qPrintable(r.message));
        QCOMPARE(s.secret(secretKeys("rule34.xxx").apiKey), kKey);
        // The stored one checks out.
        r = s.tb.run(&SourceService::validateSettingsOn, QString("rule34.xxx"), QString(),
                     QString());
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(changed.count() >= 1);
        // Cleared: no longer usable, since it needs a key.
        r = s.tb.run(&SourceService::clearSettingsOn, QString("rule34.xxx"));
        QVERIFY2(r.ok, qPrintable(r.message));
        QVERIFY(s.secret(secretKeys("rule34.xxx").apiKey).isEmpty());
        QVERIFY(!s.registry()->usable("rule34.xxx", false));
        // Gelbooru's keys were never touched.
        QVERIFY(s.secret(gelbooru_keys::apiKey).isEmpty());
        QCOMPARE(
            s.tb.run(&SourceService::validateSettingsOn, QString("nowhere.net"), kUser, kKey).code,
            QString("NOT_FOUND"));
    }

    // G15: a key check still out when its booru is removed must not put the key back into the
    // keychain: nothing in the app could delete it from there any more.
    void removedBooruKeepsNoKeyFromACheckStillOut()
    {
        Setup s({"api.rule34.xxx", "rule34.xxx"});
        s.site.needsKey = true;
        QVERIFY(s.add("rule34.xxx", kUser, kKey).ok);
        s.site.holdPosts = true;
        std::optional<Result> checked;
        s.tb.svc<SourceService>()->validateSettingsOn(
            "rule34.xxx", kUser, kKey, Reply([&](const Result &r) { checked = r; }));
        QTRY_COMPARE(s.server.held(), 1);
        QVERIFY(s.tb.run(&BooruRegistry::remove, QString("rule34.xxx")).ok);
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QCOMPARE(s.secret(keys.apiKey), QString());
        s.server.release(); // the site accepts the key
        QTRY_VERIFY(checked);
        QVERIFY(!s.entry("rule34.xxx"));
        QCOMPARE(s.secret(keys.userId), QString());
        QCOMPARE(s.secret(keys.apiKey), QString());
        QCOMPARE(s.secret(keys.validated), QString());
    }

    // G24: a switched-off booru gets media requests only, so its key can't be checked. That is
    // said, not that the site "could not be reached".
    void keyCheckOfASwitchedOffBooruDoesNotBlameTheSite()
    {
        Setup s({"api.rule34.xxx", "rule34.xxx"});
        s.site.needsKey = true;
        QVERIFY(s.add("rule34.xxx", kUser, kKey).ok);
        QVERIFY(s.tb.run(&BooruRegistry::setEnabled, QString("rule34.xxx"), false).ok);
        const Result r =
            s.tb.run(&SourceService::validateSettingsOn, QString("rule34.xxx"), kUser, kKey);
        QCOMPARE(r.code, QString("BOORU_UNAVAILABLE"));
        QCOMPARE(r.message, QString("Rule34.xxx is switched off"));
    }

    // G21: a key check of a booru whose ratings come from the JSON page needs only the first page
    // (its client is gone by the time that one arrives).
    void keyCheckOnABooruWithJsonRatings()
    {
        Setup s({"mybooru.net"});
        s.site.generalAsQ = true;
        QVERIFY(s.add("mybooru.net").ok);
        QVERIFY(s.entry("mybooru.net")->profile.jsonRatings);
        s.site.postsBody = posts(1, {post(1, "q", "tree")});
        const Result r =
            s.tb.run(&SourceService::validateSettingsOn, QString("mybooru.net"), kUser, kKey);
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(s.secret(secretKeys("mybooru.net").apiKey), kKey);
    }

    // ---- an icon fetched later (Gelbooru's, or one missing since the add) ----

    void refreshIconStoresGelbooruIcon()
    {
        Setup s({"gelbooru.com"});
        QSignalSpy changed(s.registry(), &BooruRegistry::changed);
        const Result r = s.tb.run(&BooruSetup::refreshIcon, QString("gelbooru"));
        QVERIFY2(r.ok, qPrintable(r.message));
        QCOMPARE(changed.count(), 1);
        QImage icon;
        QVERIFY(icon.loadFromData(s.entry("gelbooru")->iconPng, "PNG"));
        QCOMPARE(icon.size(), QSize(32, 32));
        // One request, for the favicon alone.
        QCOMPARE(s.server.requests().size(), 1);
        QCOMPARE(s.server.requests().first().target, QByteArray("/favicon.ico"));
    }

    void refreshIconFailureKeepsTheLetterTile_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("404") << 404 << QByteArray("nope");
        QTest::newRow("not an image") << 200 << QByteArray("<html>not an icon</html>");
        QTest::newRow("png of 512 px") << 200 << pngIcon(512);
    }
    void refreshIconFailureKeepsTheLetterTile()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        Setup s({"gelbooru.com"});
        s.site.icon = FakeBooru::iconResponse(body);
        s.site.icon.status = status;
        QSignalSpy changed(s.registry(), &BooruRegistry::changed);
        const Result r = s.tb.run(&BooruSetup::refreshIcon, QString("gelbooru"));
        QVERIFY(!r.ok);
        QVERIFY(s.entry("gelbooru")->iconPng.isEmpty());
        QCOMPARE(changed.count(), 0);
        QCOMPARE(s.tb.run(&BooruSetup::refreshIcon, QString("nowhere.net")).code,
                 QString("NOT_FOUND"));
    }

    void missingIconsAreFetchedOncePerStart()
    {
        TestBackend tb;
        FakeBooru gelbooru, safebooru, tbib;
        FakeHttpServer gelbooruServer([&](const FakeRequest &r) { return gelbooru.answer(r); });
        FakeHttpServer safebooruServer([&](const FakeRequest &r) { return safebooru.answer(r); });
        FakeHttpServer tbibServer([&](const FakeRequest &r) { return tbib.answer(r); });
        auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        fetcher->setTestHostOverride("gelbooru.com", QUrl(gelbooruServer.baseUrl()));
        fetcher->setTestHostOverride("safebooru.org", QUrl(safebooruServer.baseUrl()));
        fetcher->setTestHostOverride("tbib.org", QUrl(tbibServer.baseUrl()));
        auto *registry = tb.svc<BooruRegistry>();
        // Both were added, so both had their fetch: Safebooru got an icon, TBIB none.
        QVERIFY(tb.run(&BooruRegistry::add, knownBooru("safebooru.org"), pngIcon(32)).ok);
        QVERIFY(tb.run(&BooruRegistry::add, knownBooru("tbib.org"), QByteArray()).ok);
        auto *setup = tb.svc<BooruSetup>();
        setup->fetchMissingIcons();
        setup->fetchMissingIcons(); // once per start
        const auto entryOf = [registry](const QString &id) {
            for (const BooruRegistry::Entry &e : registry->entries())
                if (e.profile.id == id)
                    return e;
            return BooruRegistry::Entry();
        };
        QTRY_VERIFY(!entryOf("gelbooru").iconPng.isEmpty());
        QVERIFY(entryOf("gelbooru").iconTried);
        QCOMPARE(entryOf("safebooru.org").iconPng, pngIcon(32));
        QTest::qWait(100);
        QCOMPARE(gelbooruServer.requests().size(), 1);
        QCOMPARE(tbibServer.requests().size(), 0);
        QCOMPARE(safebooruServer.requests().size(), 0);
        QVERIFY(entryOf("tbib.org").iconPng.isEmpty());
    }

    void aFailedIconIsNotAskedForAgain()
    {
        QTemporaryDir dir;
        const DataPaths paths{dir.path() + "/data", dir.path() + "/cache"};
        FakeBooru gelbooru;
        gelbooru.icon.status = 404;
        FakeHttpServer server([&](const FakeRequest &r) { return gelbooru.answer(r); });
        const auto start = [&] {
            auto backend = std::make_unique<Backend>(paths);
            QString err;
            if (!backend->open(&err))
                qFatal("backend open failed: %s", qPrintable(err));
            waitForBoorus(*backend);
            qobject_cast<GelbooruFetcher *>(backend->fetcher())
                ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
            backend->service<BooruSetup>()->fetchMissingIcons();
            return backend;
        };
        {
            auto backend = start();
            auto *registry = backend->service<BooruRegistry>();
            QTRY_VERIFY(registry->entries().first().iconTried);
            QVERIFY(registry->entries().first().iconPng.isEmpty());
            QCOMPARE(server.requests().size(), 1);
        }
        {
            auto backend = start();
            QVERIFY(backend->service<BooruRegistry>()->entries().first().iconTried);
            QTest::qWait(200);
            QCOMPARE(server.requests().size(), 1);
        }
    }
};

QTEST_GUILESS_MAIN(TstBooruSetup)
#include "tst_boorusetup.moc"
