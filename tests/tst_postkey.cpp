#include "core/postkey.h"

#include <QtTest>

using namespace panbooru::core;

class TstPostKey : public QObject
{
    Q_OBJECT
private slots:
    void roundTrip()
    {
        QCOMPARE(PostKey::parse("123"), (PostKey{"gelbooru", "123"}));
        QCOMPARE(PostKey::parse("rule34.xxx:123"), (PostKey{"rule34.xxx", "123"}));
        QCOMPARE(PostKey::parse(":123"), (PostKey{"gelbooru", "123"}));
        QCOMPARE((PostKey{"gelbooru", "123"}).toString(), QString("123"));
        QCOMPARE((PostKey{"rule34.xxx", "123"}).toString(), QString("rule34.xxx:123"));
        QCOMPARE((PostKey{"rule34.xxx", ""}).toString(), QString());
        QCOMPARE((PostKey{"gelbooru", ""}).toString(), QString());
    }
    void idsOfOneBooru()
    {
        const QStringList keys{"safebooru.org:7", "7", "rule34.xxx:8", "safebooru.org:9",
                               "safebooru.org:7", "gelbooru:10"};
        QCOMPARE(idsOnBooru(keys, "safebooru.org"), QStringList({"7", "9"}));
        QCOMPARE(idsOnBooru(keys, "gelbooru"), QStringList({"7", "10"}));
        QCOMPARE(idsOnBooru(keys, ""), QStringList({"7", "10"}));
        QCOMPARE(idsOnBooru({}, "gelbooru"), QStringList());
    }
    void pages()
    {
        QCOMPARE(postPageUrl({"gelbooru", "5"}),
                 QString("https://gelbooru.com/index.php?page=post&s=view&id=5"));
        QCOMPARE(postPageUrl({"rule34.xxx", "5"}),
                 QString("https://rule34.xxx/index.php?page=post&s=view&id=5"));
        QCOMPARE(postPageUrl({"local", "5"}), QString());
        QCOMPARE(postPageUrl({"Evil Host.com/x", "5"}), QString());
    }
};

QTEST_APPLESS_MAIN(TstPostKey)
#include "tst_postkey.moc"
