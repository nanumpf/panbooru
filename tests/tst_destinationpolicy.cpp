#include "backend/net/destinationpolicy.h"

#include <QtTest>

using namespace panbooru::backend;

class TstDestinationPolicy : public QObject
{
    Q_OBJECT
    DestinationOptions opts;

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
