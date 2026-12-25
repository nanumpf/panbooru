#include "core/booruprofile.h"

#include <QtTest>

using namespace panbooru::core;

class TstBooruProfile : public QObject
{
    Q_OBJECT
private slots:
    void knownValues()
    {
        const QList<BooruProfile> &list = knownBoorus();
        QCOMPARE(list.size(), 5);
        const auto find = [&](const QString &id) {
            for (const BooruProfile &p : list) {
                if (p.id == id)
                    return p;
            }
            return BooruProfile{};
        };
        const BooruProfile safebooru = find("safebooru.org");
        QCOMPARE(safebooru.name, QString("Safebooru"));
        QCOMPARE(safebooru.siteHost, QString("safebooru.org"));
        QCOMPARE(safebooru.apiHost, QString("safebooru.org"));
        QVERIFY(safebooru.xml);
        QCOMPARE(safebooru.orStyle, OrStyle::Parens);
        QVERIFY(safebooru.hasGeneral);
        QVERIFY(!safebooru.needsKey);
        QCOMPARE(find("tbib.org").orStyle, OrStyle::None);
        QVERIFY(find("tbib.org").hasGeneral);
        QCOMPARE(find("tbib.org").name, QString("TBIB"));
        QVERIFY(!find("xbooru.com").hasGeneral);
        QCOMPARE(find("xbooru.com").orStyle, OrStyle::Parens);
        QCOMPARE(find("hypnohub.net").name, QString("HypnoHub"));
        QVERIFY(!find("hypnohub.net").hasGeneral);
        const BooruProfile r34 = find("rule34.xxx");
        QCOMPARE(r34.name, QString("Rule34.xxx"));
        QCOMPARE(r34.siteHost, QString("rule34.xxx"));
        QCOMPARE(r34.apiHost, QString("api.rule34.xxx"));
        QCOMPARE(r34.orStyle, OrStyle::Parens);
        QVERIFY(!r34.hasGeneral);
        QVERIFY(r34.needsKey);
        QVERIFY(r34.postTagInfo);
        QCOMPARE(r34.apiPerMinute, 60);
        for (const BooruProfile &p : list)
            if (p.id != "rule34.xxx")
                QVERIFY(!p.postTagInfo && p.apiPerMinute == 0);
        for (const BooruProfile &p : list)
            QVERIFY(!p.id.isEmpty() && p.xml);

        const BooruProfile gel = gelbooruProfile();
        QCOMPARE(gel.id, QString("gelbooru"));
        QCOMPARE(gel.name, QString("Gelbooru"));
        QCOMPARE(gel.siteHost, QString("gelbooru.com"));
        QCOMPARE(gel.apiHost, QString("gelbooru.com"));
        QVERIFY(!gel.xml);
        QCOMPARE(gel.orStyle, OrStyle::Braces);
        QVERIFY(gel.hasGeneral);
        QVERIFY(gel.needsKey);
    }
    void json()
    {
        QList<BooruProfile> all = knownBoorus();
        all.append(gelbooruProfile());
        for (const BooruProfile &p : all)
            QCOMPARE(profileFromJson(p.id, profileToJson(p)), std::optional<BooruProfile>(p));
    }
    void jsonDefaultsAndRefusals()
    {
        const auto parsed = profileFromJson(
            "x.org", {{"name", "X"}, {"siteHost", "x.org"}, {"orStyle", "none"}});
        QVERIFY(parsed);
        QCOMPARE(parsed->apiHost, QString("x.org"));
        QVERIFY(parsed->xml);
        QVERIFY(!parsed->hasGeneral && !parsed->needsKey);
        QVERIFY(!parsed->postTagInfo);
        QCOMPARE(parsed->apiPerMinute, 0);

        // Rule34.xxx stored before the fields existed gets the site's values; stored ones win.
        QJsonObject r34{{"name", "Rule34.xxx"}, {"siteHost", "rule34.xxx"},
                        {"apiHost", "api.rule34.xxx"}, {"orStyle", "parens"}};
        const auto old = profileFromJson("rule34.xxx", r34);
        QVERIFY(old && old->postTagInfo);
        QCOMPARE(old->apiPerMinute, 60);
        r34.insert("postTagInfo", false);
        r34.insert("apiPerMinute", 30);
        const auto stored = profileFromJson("rule34.xxx", r34);
        QVERIFY(stored && !stored->postTagInfo);
        QCOMPARE(stored->apiPerMinute, 30);

        const QJsonObject good{{"name", "X"}, {"siteHost", "x.org"}, {"orStyle", "parens"}};
        QVERIFY(profileFromJson("x.org", good));
        QVERIFY(!profileFromJson("", good));
        QVERIFY(!profileFromJson("other.org", good));
        QVERIFY(profileFromJson("gelbooru", {{"name", "G"}, {"siteHost", "x.org"},
                                              {"orStyle", "none"}}));
        QVERIFY(!profileFromJson("x.org", {}));
        QJsonObject bad = good;
        bad["orStyle"] = "weird";
        QVERIFY(!profileFromJson("x.org", bad));
        bad = good;
        bad["siteHost"] = "x.org/evil";
        QVERIFY(!profileFromJson("x.org", bad));
        bad = good;
        bad["apiHost"] = "127.0.0.1";
        QVERIFY(!profileFromJson("x.org", bad));
        bad = good;
        bad["name"] = "";
        QVERIFY(!profileFromJson("x.org", bad));
    }
    // Credentials go to the API host: it must be the site itself or below it.
    void apiHostBelongsToSite()
    {
        const QJsonObject good{{"name", "X"}, {"siteHost", "x.org"}, {"orStyle", "parens"}};
        QJsonObject json = good;
        json["apiHost"] = "api.x.org";
        QCOMPARE(profileFromJson("x.org", json)->apiHost, QString("api.x.org"));
        json["apiHost"] = "x.org";
        QVERIFY(profileFromJson("x.org", json));
        for (const char *host : {"evil.org", "evilx.org", "x.org.evil.com", "apix.org"}) {
            json["apiHost"] = host;
            QVERIFY2(!profileFromJson("x.org", json), host);
        }
    }
    void addresses()
    {
        QCOMPARE(parseBooruAddress("HTTP://WWW.Rule34.xxx/index.php?page=post").host,
                 QString("rule34.xxx"));
        QCOMPARE(parseBooruAddress(" safebooru.org/ ").host, QString("safebooru.org"));
        QCOMPARE(parseBooruAddress("https://safebooru.org#top").host, QString("safebooru.org"));
        QCOMPARE(parseBooruAddress("www.tbib.org?x=1").host, QString("tbib.org"));
        QCOMPARE(parseBooruAddress("api.rule34.xxx").host, QString("api.rule34.xxx"));
        QCOMPARE(parseBooruAddress("a-b.example.co.uk").host, QString("a-b.example.co.uk"));
        QCOMPARE(parseBooruAddress("rule34.xxx/index.php?u=http://x").host, QString("rule34.xxx"));
        QCOMPARE(parseBooruAddress("rule34.xxx#http://x").host, QString("rule34.xxx"));
        QVERIFY(parseBooruAddress("rule34.xxx").ok);
        QVERIFY(parseBooruAddress("rule34.xxx").reason.isEmpty());
    }
    void refusedAddresses()
    {
        for (const char *bad :
             {"", "   ", "localhost", "127.0.0.1", "10.0.0.1/x", "http://[::1]/", "[::1]", "::1",
              "2001:db8::1", "https://a.b:8443", "a.b:80", "user@a.b", "user:pw@a.b", "not a host",
              "ftp://a.b", "a..b", "-a.b", "a-.b", "a.b_c", "a.1", "http://", "/path", ".b.c"}) {
            const BooruAddress a = parseBooruAddress(QString::fromLatin1(bad));
            QVERIFY2(!a.ok, bad);
            if (!a.ok) {
                QVERIFY2(!a.reason.isEmpty(), bad);
                QVERIFY2(!a.reason.contains(QChar(0x00B7)), bad);
                QVERIFY2(a.host.isEmpty(), bad);
            }
        }
    }
};

QTEST_APPLESS_MAIN(TstBooruProfile)
#include "tst_booruprofile.moc"
