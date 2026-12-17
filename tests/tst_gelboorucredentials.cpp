#include <QtTest>

#include "backend/source/gelbooruclient.h"
#include "core/gelboorucredentials.h"

using namespace panbooru::core;
using panbooru::backend::BooruSecretKeys;
using panbooru::backend::secretKeys;
namespace gelbooru_keys = panbooru::backend::gelbooru_keys;

// Placeholder values only; never real credentials.
class TstGelbooruCredentials : public QObject
{
    Q_OBJECT

private slots:
    void parses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("userId");
        QTest::addColumn<QString>("apiKey");
        QTest::newRow("as shown") << "&api_key=abc123def&user_id=4242" << "4242" << "abc123def";
        QTest::newRow("no leading &") << "api_key=abc123def&user_id=4242" << "4242" << "abc123def";
        QTest::newRow("reversed") << "&user_id=4242&api_key=abc123def" << "4242" << "abc123def";
        QTest::newRow("whitespace") << "  \t&api_key=abc123def&user_id=4242 \n" << "4242" << "abc123def";
        QTest::newRow("encoded") << "&api_key=ab%2Bc%3D%3D&user_id=%34%32" << "42" << "ab+c==";
        QTest::newRow("encoded names") << "&api%5Fkey=k1&user%5Fid=7" << "7" << "k1";
        QTest::newRow("upper-case names") << "&API_KEY=k1&User_Id=7" << "7" << "k1";
        QTest::newRow("double &") << "&&api_key=k1&&user_id=7&" << "7" << "k1";
        QTest::newRow("extra params") << "&page=dapi&api_key=k1&user_id=7&json=1" << "7" << "k1";
        QTest::newRow("url") << "https://gelbooru.com/index.php?page=dapi&api_key=k1&user_id=7" << "7" << "k1";
        QTest::newRow("spaces around values") << "&api_key= k1 &user_id= 7 " << "7" << "k1";
        QTest::newRow("later wins") << "&api_key=old&user_id=1&api_key=new" << "1" << "new";
    }

    void parses()
    {
        QFETCH(QString, text);
        QFETCH(QString, userId);
        QFETCH(QString, apiKey);
        QVERIFY(looksLikeGelbooruCredentials(text));
        const auto parsed = parseGelbooruCredentials(text);
        QVERIFY(parsed.has_value());
        QCOMPARE(parsed->userId, userId);
        QCOMPARE(parsed->apiKey, apiKey);
    }

    void rejects_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("empty") << "";
        QTest::newRow("plain key") << "abc123def";
        QTest::newRow("plain id") << "4242";
        QTest::newRow("key only") << "&api_key=abc123def";
        QTest::newRow("id only") << "&user_id=4242";
        QTest::newRow("empty key") << "&api_key=&user_id=4242";
        QTest::newRow("empty id") << "&api_key=k1&user_id=";
        QTest::newRow("non-digit id") << "&api_key=k1&user_id=12a";
        QTest::newRow("key with space") << "&api_key=k%201&user_id=7";
        QTest::newRow("no value") << "&api_key&user_id=7";
    }

    void rejects()
    {
        QFETCH(QString, text);
        QVERIFY(!parseGelbooruCredentials(text).has_value());
    }

    // Each booru's credentials live under their own keys; Gelbooru's keep their old names.
    void secretKeyNames()
    {
        const BooruSecretKeys gel = secretKeys("gelbooru");
        QCOMPARE(gel.userId, QString("gelbooru.userId"));
        QCOMPARE(gel.apiKey, QString("gelbooru.apiKey"));
        QCOMPARE(gel.validated, QString("gelbooru.validated"));
        QCOMPARE(gel.userId, gelbooru_keys::userId);
        QCOMPARE(gel.apiKey, gelbooru_keys::apiKey);
        QCOMPARE(gel.validated, gelbooru_keys::validated);
        const BooruSecretKeys r34 = secretKeys("rule34.xxx");
        QCOMPARE(r34.userId, QString("booru.rule34.xxx.userId"));
        QCOMPARE(r34.apiKey, QString("booru.rule34.xxx.apiKey"));
        QCOMPARE(r34.validated, QString("booru.rule34.xxx.validated"));
        QVERIFY(secretKeys("safebooru.org").apiKey != r34.apiKey);
    }

    void detection()
    {
        QVERIFY(!looksLikeGelbooruCredentials("4242"));
        QVERIFY(!looksLikeGelbooruCredentials("abc123def"));
        QVERIFY(looksLikeGelbooruCredentials("&user_id=4242"));
        QVERIFY(looksLikeGelbooruCredentials("API_KEY=x"));
    }
};

QTEST_APPLESS_MAIN(TstGelbooruCredentials)
#include "tst_gelboorucredentials.moc"
