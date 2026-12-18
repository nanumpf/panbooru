#include "backend/net/destinationpolicy.h"
#include "core/booruprofile.h"

#include <QtTest>

using namespace panbooru::backend;

class TstDestinationPolicy : public QObject
{
    Q_OBJECT
    DestinationOptions opts;

    static panbooru::core::BooruProfile profile(const QString &id)
    {
        for (const auto &p : panbooru::core::knownBoorus())
            if (p.id == id)
                return p;
        qFatal("unknown booru");
    }
    static QList<DestinationOptions> all()
    {
        QList<DestinationOptions> out{
            DestinationOptions::forProfile(panbooru::core::gelbooruProfile())};
        for (const auto &p : panbooru::core::knownBoorus())
            out << DestinationOptions::forProfile(p);
        return out;
    }

private slots:
    void accepted_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<int>("kind");
        QTest::newRow("api") << "https://gelbooru.com/index.php?page=dapi&s=post&q=index&json=1"
                             << int(FetchKind::Api);
        QTest::newRow("media flat") << "https://gelbooru.com/images/abc.png" << int(FetchKind::Media);
        QTest::newRow("media image") << "https://img3.gelbooru.com/images/0a/1b/x_y-z.jpg"
                                     << int(FetchKind::Media);
        QTest::newRow("media thumb") << "https://img4.gelbooru.com/thumbnails/0a/1b/thumbnail_x.jpg"
                                     << int(FetchKind::Media);
        QTest::newRow("media sample") << "https://img12.gelbooru.com/samples/ff/00/sample_x.jpg"
                                      << int(FetchKind::Media);
    }
    void accepted()
    {
        QFETCH(QString, url);
        QFETCH(int, kind);
        const Verdict v = checkUrl(QUrl(url), FetchKind(kind), opts);
        QVERIFY2(v.ok, qPrintable(v.reason));
    }

    void rejected_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("reason");
        const int api = int(FetchKind::Api), media = int(FetchKind::Media);
        QTest::newRow("http") << "http://gelbooru.com/index.php" << api << "scheme";
        QTest::newRow("ftp") << "ftp://gelbooru.com/index.php" << api << "scheme";
        QTest::newRow("file") << "file:///etc/passwd" << api << "invalid-url";
        QTest::newRow("relative") << "/index.php" << api << "invalid-url";
        QTest::newRow("userinfo") << "https://user:pw@gelbooru.com/index.php" << api << "userinfo";
        QTest::newRow("userinfo only name") << "https://user@gelbooru.com/index.php" << api
                                            << "userinfo";
        QTest::newRow("userinfo host trick") << "https://gelbooru.com@evil.test/index.php" << api
                                             << "userinfo";
        QTest::newRow("fragment") << "https://gelbooru.com/index.php#x" << api << "fragment";
        QTest::newRow("explicit port") << "https://gelbooru.com:8443/index.php" << api << "port";
        QTest::newRow("default port spelled out") << "https://gelbooru.com:443/index.php" << api
                                                  << "port";
        QTest::newRow("ipv4 literal") << "https://93.184.216.34/index.php" << api << "ip-literal";
        QTest::newRow("loopback literal") << "https://127.0.0.1/index.php" << api << "ip-literal";
        QTest::newRow("ipv6 literal") << "https://[2606:2800:220:1::1]/index.php" << api
                                      << "ip-literal";
        QTest::newRow("ipv6 loopback") << "https://[::1]/index.php" << api << "ip-literal";
        QTest::newRow("decimal ip") << "https://2130706433/index.php" << api << "ip-literal";
        QTest::newRow("hex ip") << "https://0x7f000001/index.php" << api << "ip-literal";
        QTest::newRow("short ip") << "https://127.1/index.php" << api << "ip-literal";
        QTest::newRow("unknown host") << "https://evil.test/index.php" << api << "host";
        QTest::newRow("lookalike suffix") << "https://gelbooru.com.evil.test/index.php" << api
                                          << "host";
        QTest::newRow("lookalike prefix") << "https://evilgelbooru.com/index.php" << api << "host";
        QTest::newRow("subdomain not api") << "https://img3.gelbooru.com/index.php" << api << "host";
        QTest::newRow("trailing dot") << "https://gelbooru.com./index.php" << api << "host";
        QTest::newRow("api wrong path") << "https://gelbooru.com/other.php" << api << "path";
        QTest::newRow("api traversal") << "https://gelbooru.com/x/../index.php" << api << "path";
        QTest::newRow("media query") << "https://img3.gelbooru.com/images/0a/1b/x.jpg?a=1" << media
                                     << "query";
        QTest::newRow("media empty query") << "https://img3.gelbooru.com/images/0a/1b/x.jpg?" << media
                                           << "query";
        QTest::newRow("media unknown host") << "https://cdn.evil.test/images/0a/1b/x.jpg" << media
                                            << "host";
        QTest::newRow("media shard of other") << "https://img3.evil.test/images/0a/1b/x.jpg" << media
                                              << "host";
        QTest::newRow("media dotdot") << "https://img3.gelbooru.com/images/../../etc/passwd" << media
                                      << "path";
        QTest::newRow("media encoded dotdot")
            << "https://img3.gelbooru.com/images/0a/%2e%2e/x.jpg" << media << "path";
        QTest::newRow("media bad dir") << "https://img3.gelbooru.com/images/ZZ/1b/x.jpg" << media
                                       << "path";
        QTest::newRow("media wrong root") << "https://img3.gelbooru.com/private/0a/1b/x.jpg" << media
                                          << "path";
        QTest::newRow("media api path") << "https://gelbooru.com/index.php" << media << "path";
        QTest::newRow("media extra segment") << "https://img3.gelbooru.com/images/0a/1b/c/x.jpg"
                                             << media << "path";
        QTest::newRow("media percent in name") << "https://img3.gelbooru.com/images/0a/1b/x%2Fy.jpg"
                                               << media << "path";
    }
    void rejected()
    {
        QFETCH(QString, url);
        QFETCH(int, kind);
        QFETCH(QString, reason);
        const Verdict v = checkUrl(QUrl(url), FetchKind(kind), opts);
        QVERIFY2(!v.ok, "was accepted");
        QCOMPARE(v.reason, reason);
    }

    // ---- other boorus ----

    void gelbooruRulesAreUnchanged()
    {
        // Gelbooru's profile gives today's options plus its own icon, and they are what
        // `accepted` and `rejected` above run against.
        DestinationOptions withIcon;
        withIcon.iconHost = QStringLiteral("gelbooru.com");
        QVERIFY(DestinationOptions::forProfile(panbooru::core::gelbooruProfile()) == withIcon);
        const DestinationOptions g;
        QCOMPARE(g.booru, QString("gelbooru"));
        QVERIFY(g.mediaDomains.isEmpty());
        QVERIFY(g.extraApiPaths.isEmpty());
        QVERIFY(g.iconHost.isEmpty());
        QVERIFY(!g.numberedMediaDirs);
        QVERIFY(!g.mediaOnly);
        // Routed through the default list, every Gelbooru answer is the same as checkUrl's.
        const QList<DestinationOptions> only{g};
        const QUrl api("https://gelbooru.com/index.php?page=dapi");
        QCOMPARE(route(api, FetchKind::Api, only).booru, QString("gelbooru"));
        QVERIFY(route(api, FetchKind::Api, only).verdict.ok);
        QCOMPARE(route(QUrl("https://img3.gelbooru.com/images/0a/1b/x.jpg"), FetchKind::Media, only)
                     .booru,
                 QString("gelbooru"));
        // Gelbooru has no numbered directories and no autocomplete.php; the defaults no icon.
        QCOMPARE(checkUrl(QUrl("https://img3.gelbooru.com/images/4449/x.jpg"), FetchKind::Media, g)
                     .reason,
                 QString("path"));
        QCOMPARE(
            checkUrl(QUrl("https://gelbooru.com/autocomplete.php?q=a"), FetchKind::Api, g).reason,
            QString("path"));
        QCOMPARE(checkUrl(QUrl("https://gelbooru.com/favicon.ico"), FetchKind::Icon, g).reason,
                 QString("host"));
    }

    void gelbooruIconOnly()
    {
        // Exactly https://gelbooru.com/favicon.ico, and only as an icon.
        const QList<DestinationOptions> list = all();
        const Routed icon = route(QUrl("https://gelbooru.com/favicon.ico"), FetchKind::Icon, list);
        QVERIFY2(icon.verdict.ok, qPrintable(icon.verdict.reason));
        QCOMPARE(icon.booru, QString("gelbooru"));
        QCOMPARE(route(QUrl("https://img3.gelbooru.com/favicon.ico"), FetchKind::Icon, list)
                     .verdict.reason,
                 QString("host"));
        QCOMPARE(route(QUrl("https://gelbooru.com/favicon.png"), FetchKind::Icon, list)
                     .verdict.reason,
                 QString("path"));
        QCOMPARE(route(QUrl("https://gelbooru.com/favicon.ico?x"), FetchKind::Icon, list)
                     .verdict.reason,
                 QString("query"));
        QVERIFY(!route(QUrl("https://gelbooru.com/favicon.ico"), FetchKind::Media, list).verdict.ok);
        QVERIFY(!route(QUrl("https://gelbooru.com/index.php"), FetchKind::Icon, list).verdict.ok);
    }

    // The first destination that owns the URL's host decides: when it refuses (switched off to
    // media only, wrong path), a later destination never accepts in its place.
    void hostOwnerDecides()
    {
        DestinationOptions off = DestinationOptions::forProfile(profile("tbib.org"));
        off.mediaOnly = true;
        const DestinationOptions on = DestinationOptions::forProfile(profile("tbib.org"));
        const QUrl api("https://tbib.org/index.php?page=dapi");
        QVERIFY(route(api, FetchKind::Api, {on}).verdict.ok);
        Routed r = route(api, FetchKind::Api, {off, on});
        QVERIFY(!r.verdict.ok);
        QCOMPARE(r.verdict.reason, QString("media-only"));
        QCOMPARE(r.booru, QString());

        DestinationOptions narrow = on;
        narrow.extraApiPaths.clear();
        const QUrl autocomplete("https://tbib.org/autocomplete.php?q=a");
        r = route(autocomplete, FetchKind::Api, {narrow, on});
        QCOMPARE(r.verdict.reason, QString("path"));
        // A destination that doesn't own the host is passed over.
        QVERIFY(route(autocomplete, FetchKind::Api,
                      {DestinationOptions::forProfile(profile("xbooru.com")), on})
                    .verdict.ok);
    }

    void forProfileOfAnotherBooru()
    {
        const auto o = DestinationOptions::forProfile(profile("rule34.xxx"));
        QCOMPARE(o.booru, QString("rule34.xxx"));
        QCOMPARE(o.apiHosts, QStringList{"api.rule34.xxx"});
        QCOMPARE(o.apiPath, QString("/index.php"));
        QCOMPARE(o.extraApiPaths, QStringList{"/autocomplete.php"});
        QVERIFY(o.mediaHosts.isEmpty());
        QVERIFY(o.mediaShardSuffixes.isEmpty());
        QCOMPARE(o.mediaDomains, QStringList{"rule34.xxx"});
        QCOMPARE(o.iconHost, QString("rule34.xxx"));
        QVERIFY(o.numberedMediaDirs);
        QVERIFY(!o.mediaOnly);
    }

    void otherBooruAccepted_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("booru");
        const int api = int(FetchKind::Api), media = int(FetchKind::Media),
                  icon = int(FetchKind::Icon);
        QTest::newRow("tbib numbered")
            << "https://tbib.org/images/9516/eaefbf.png" << media << "tbib.org";
        QTest::newRow("xbooru img host")
            << "https://img.xbooru.com/images/607/a.gif" << media << "xbooru.com";
        QTest::newRow("hypnohub hex pairs")
            << "https://hypnohub.net/images/b1/2e/b12e.png" << media << "hypnohub.net";
        QTest::newRow("rule34 thumbnail")
            << "https://wimg.rule34.xxx/thumbnails/12/thumbnail_a.jpg" << media << "rule34.xxx";
        QTest::newRow("rule34 cdn sample")
            << "https://api-cdn.rule34.xxx/samples/4449/sample_a-b_c.jpg" << media << "rule34.xxx";
        QTest::newRow("rule34 autocomplete")
            << "https://api.rule34.xxx/autocomplete.php?q=a" << api << "rule34.xxx";
        QTest::newRow("rule34 api")
            << "https://api.rule34.xxx/index.php?page=dapi&s=post" << api << "rule34.xxx";
        QTest::newRow("tbib api") << "https://tbib.org/index.php?page=dapi" << api << "tbib.org";
        QTest::newRow("tbib icon") << "https://tbib.org/favicon.ico" << icon << "tbib.org";
        QTest::newRow("gelbooru api")
            << "https://gelbooru.com/index.php?page=dapi" << api << "gelbooru";
        QTest::newRow("gelbooru media")
            << "https://img3.gelbooru.com/images/0a/1b/x.jpg" << media << "gelbooru";
    }
    void otherBooruAccepted()
    {
        QFETCH(QString, url);
        QFETCH(int, kind);
        QFETCH(QString, booru);
        const Routed r = route(QUrl(url), FetchKind(kind), all());
        QVERIFY2(r.verdict.ok, qPrintable(r.verdict.reason));
        QCOMPARE(r.booru, booru);
    }

    void otherBooruRejected_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("reason");
        const int api = int(FetchKind::Api), media = int(FetchKind::Media),
                  icon = int(FetchKind::Icon);
        QTest::newRow("lookalike prefix")
            << "https://eviltbib.org/images/1/a.png" << media << "host";
        QTest::newRow("lookalike suffix")
            << "https://tbib.org.evil.com/images/1/a.png" << media << "host";
        QTest::newRow("trailing dot") << "https://tbib.org./images/1/a.png" << media << "host";
        QTest::newRow("dotdot") << "https://tbib.org/images/1/../2/a.png" << media << "path";
        QTest::newRow("encoded dotdot")
            << "https://tbib.org/images/1/%2e%2e/a.png" << media << "path";
        QTest::newRow("encoded slash") << "https://tbib.org/images/1/a%2Fb.png" << media << "path";
        QTest::newRow("encoded dotdot upper")
            << "https://tbib.org/images/1/%2E%2E/a.png" << media << "path";
        QTest::newRow("encoded dotdot name")
            << "https://tbib.org/images/1/%2e%2e" << media << "path";
        QTest::newRow("encoded backslash")
            << "https://tbib.org/images/1/a%5Cb.png" << media << "path";
        QTest::newRow("wrong root") << "https://tbib.org/admin/a.png" << media << "path";
        QTest::newRow("flat images") << "https://tbib.org/images/a.png" << media << "path";
        QTest::newRow("extra segment") << "https://tbib.org/images/1/2/a.png" << media << "path";
        QTest::newRow("hex dir not pair")
            << "https://hypnohub.net/images/b1/a.png" << media << "path";
        QTest::newRow("upper hex pair")
            << "https://hypnohub.net/images/B1/2E/a.png" << media << "path";
        QTest::newRow("empty name") << "https://tbib.org/images/1/" << media << "path";
        QTest::newRow("media query") << "https://tbib.org/images/1/a.png?x=1" << media << "query";
        QTest::newRow("http") << "http://tbib.org/images/1/a.png" << media << "scheme";
        QTest::newRow("port") << "https://tbib.org:8443/images/1/a.png" << media << "port";
        QTest::newRow("gelbooru autocomplete")
            << "https://gelbooru.com/autocomplete.php?q=a" << api << "path";
        QTest::newRow("api on site host")
            << "https://rule34.xxx/index.php?page=dapi" << api << "host";
        QTest::newRow("api on media host") << "https://img.xbooru.com/index.php" << api << "host";
        QTest::newRow("api other path") << "https://tbib.org/other.php" << api << "path";
        QTest::newRow("autocomplete on site host")
            << "https://rule34.xxx/autocomplete.php?q=a" << api << "host";
        QTest::newRow("icon subdomain") << "https://img.xbooru.com/favicon.ico" << icon << "host";
        QTest::newRow("icon on api host") << "https://api.rule34.xxx/favicon.ico" << icon << "host";
        QTest::newRow("icon other path") << "https://tbib.org/favicon.png" << icon << "path";
        QTest::newRow("icon query") << "https://tbib.org/favicon.ico?x" << icon << "query";
        QTest::newRow("icon http") << "http://tbib.org/favicon.ico" << icon << "scheme";
        QTest::newRow("media path as icon") << "https://tbib.org/images/1/a.png" << icon << "path";
        QTest::newRow("icon as media") << "https://tbib.org/favicon.ico" << media << "path";
        QTest::newRow("api as media") << "https://tbib.org/index.php" << media << "path";
    }
    void otherBooruRejected()
    {
        QFETCH(QString, url);
        QFETCH(int, kind);
        QFETCH(QString, reason);
        const Routed r = route(QUrl(url), FetchKind(kind), all());
        QVERIFY2(!r.verdict.ok, "was accepted");
        QCOMPARE(r.verdict.reason, reason);
        QVERIFY(r.booru.isEmpty());
    }

    // QUrl decodes an encoded unreserved character such as %2e while parsing, so the request goes
    // out with the plain character and the checks see exactly what is sent.
    void encodedDotIsSentDecoded()
    {
        const QUrl url("https://tbib.org/images/1/a%2Epng");
        QCOMPARE(url.path(QUrl::FullyEncoded), QString("/images/1/a.png"));
        QVERIFY(route(url, FetchKind::Media, all()).verdict.ok);
    }

    // No booru may use another booru's hosts.
    void hostsBelongToOneBooru()
    {
        const QList<DestinationOptions> tbibOnly{
            DestinationOptions::forProfile(profile("tbib.org"))};
        QCOMPARE(
            route(QUrl("https://gelbooru.com/index.php"), FetchKind::Api, tbibOnly).verdict.reason,
            QString("host"));
        QCOMPARE(
            route(QUrl("https://img3.gelbooru.com/images/0a/1b/x.jpg"), FetchKind::Media, tbibOnly)
                .verdict.reason,
            QString("host"));
        const QList<DestinationOptions> gelbooruOnly{DestinationOptions()};
        QCOMPARE(route(QUrl("https://tbib.org/images/1/a.png"), FetchKind::Media, gelbooruOnly)
                     .verdict.reason,
                 QString("host"));
        QCOMPARE(
            route(QUrl("https://api.rule34.xxx/autocomplete.php?q=a"), FetchKind::Api, gelbooruOnly)
                .verdict.reason,
            QString("host"));
        // Without any destination nothing goes out.
        QVERIFY(!route(QUrl("https://gelbooru.com/index.php"), FetchKind::Api, {}).verdict.ok);
    }

    void firstMatchingDestinationWins()
    {
        auto a = DestinationOptions::forProfile(profile("tbib.org"));
        auto b = a;
        b.booru = "second";
        QCOMPARE(route(QUrl("https://tbib.org/images/1/a.png"), FetchKind::Media, {a, b}).booru,
                 QString("tbib.org"));
        QCOMPARE(route(QUrl("https://tbib.org/images/1/a.png"), FetchKind::Media, {b, a}).booru,
                 QString("second"));
    }

    // A switched-off booru whose saved posts still download: media only.
    void mediaOnlyRefusesApiAndIcon()
    {
        auto o = DestinationOptions::forProfile(profile("rule34.xxx"));
        o.mediaOnly = true;
        QVERIFY(
            checkUrl(QUrl("https://api-cdn.rule34.xxx/images/1/a.png"), FetchKind::Media, o).ok);
        QVERIFY(!checkUrl(QUrl("https://api.rule34.xxx/index.php"), FetchKind::Api, o).ok);
        QVERIFY(
            !checkUrl(QUrl("https://api.rule34.xxx/autocomplete.php?q=a"), FetchKind::Api, o).ok);
        QVERIFY(!checkUrl(QUrl("https://rule34.xxx/favicon.ico"), FetchKind::Icon, o).ok);
        DestinationOptions g;
        g.mediaOnly = true;
        QVERIFY(
            checkUrl(QUrl("https://img3.gelbooru.com/images/0a/1b/x.jpg"), FetchKind::Media, g).ok);
        QVERIFY(!checkUrl(QUrl("https://gelbooru.com/index.php"), FetchKind::Api, g).ok);
    }

    void addresses_data()
    {
        QTest::addColumn<QString>("address");
        QTest::addColumn<bool>("blocked");
        const char *blocked[] = {
            "0.0.0.0",        "0.1.2.3",         "10.0.0.1",        "10.255.255.255",
            "127.0.0.1",      "127.8.8.8",       "169.254.169.254", "172.16.0.1",
            "172.31.255.255", "192.168.1.1",     "100.64.0.1",      "100.127.255.255",
            "192.0.2.5",      "198.51.100.5",    "203.0.113.5",     "224.0.0.1",
            "239.255.255.250", "255.255.255.255", "240.0.0.1",       "198.18.0.1",
            "::",             "::1",             "fc00::1",         "fd12:3456::1",
            "fe80::1",        "fec0::1",         "ff02::1",         "2001:db8::1",
            "::ffff:127.0.0.1", "::ffff:10.1.2.3", "::ffff:192.168.0.9", "::127.0.0.1",
            "64:ff9b::7f00:1", "2002:7f00:1::1",
        };
        for (const char *a : blocked)
            QTest::newRow(a) << QString::fromLatin1(a) << true;
        const char *allowed[] = {"93.184.216.34", "8.8.8.8",      "172.32.0.1",     "100.128.0.1",
                                 "11.0.0.1",      "169.253.0.1",  "2606:2800:220:1:248:1893:25c8:1946",
                                 "2a00:1450:4001:81b::200e", "::ffff:8.8.8.8"};
        for (const char *a : allowed)
            QTest::newRow(a) << QString::fromLatin1(a) << false;
    }
    void addresses()
    {
        QFETCH(QString, address);
        QFETCH(bool, blocked);
        QHostAddress a(address);
        QVERIFY(!a.isNull());
        QCOMPARE(isBlockedAddress(a), blocked);
    }

    void dnsAnswers()
    {
        QCOMPARE(checkAddresses({}).reason, QString("dns"));
        QVERIFY(checkAddresses({QHostAddress("93.184.216.34")}).ok);
        // One private address among public ones poisons the answer (DNS rebinding).
        QCOMPARE(checkAddresses({QHostAddress("93.184.216.34"), QHostAddress("10.0.0.5")}).reason,
                 QString("address"));
        QCOMPARE(checkAddresses({QHostAddress("::1")}).reason, QString("address"));
    }

    void redirects()
    {
        QVERIFY(checkRedirect(200).ok);
        QVERIFY(checkRedirect(404).ok);
        for (int s : {301, 302, 303, 307, 308})
            QCOMPARE(checkRedirect(s).reason, QString("redirect"));
    }

    void pinnedUrlUsesTheCheckedAddress()
    {
        const QUrl url("https://img3.gelbooru.com/images/aa/bb/x.png");
        QCOMPARE(pinnedUrl(url, {}), QUrl());
        const QUrl v4 = pinnedUrl(url, {QHostAddress("2606:4700::1"), QHostAddress("104.16.1.2")});
        QCOMPARE(v4.host(), QString("104.16.1.2")); // IPv4 preferred
        QCOMPARE(v4.path(), url.path());
        QCOMPARE(v4.scheme(), QString("https"));
        const QUrl v6 = pinnedUrl(url, {QHostAddress("2606:4700::1")});
        QCOMPARE(v6.host(), QString("2606:4700::1"));
        QVERIFY(v6.toString().contains("[2606:4700::1]"));
    }
};

QTEST_APPLESS_MAIN(TstDestinationPolicy)
#include "tst_destinationpolicy.moc"
