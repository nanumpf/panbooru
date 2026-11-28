#include "backend/secretstore.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>

using namespace panbooru::backend;

class TstSecretStore : public QObject
{
    Q_OBJECT
private slots:
    void defaultUnderTempIsFileWith0600()
    {
        QTemporaryDir dir;
        auto store = makeDefaultSecretStore(dir.path());
        QVERIFY(store->set("k", "v1"));
        QCOMPARE(store->get("k"), QString("v1"));
        QVERIFY(store->set("k", "v2"));
        QCOMPARE(store->get("k"), QString("v2"));
        const QString file = dir.path() + "/secrets.json";
        QVERIFY(QFile::exists(file));
        QCOMPARE(QFile::permissions(file) & (QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                                             QFileDevice::ReadOther | QFileDevice::WriteOther),
                QFileDevice::Permissions());
        QVERIFY(store->remove("k"));
        QCOMPARE(store->get("k"), QString());
    }

    // The real keychain is only touched when asked for explicitly.
    void platformStoreRoundTrip()
    {
        if (qEnvironmentVariableIsEmpty("PANBOORU_TEST_KEYCHAIN"))
            QSKIP("set PANBOORU_TEST_KEYCHAIN=1 to exercise the OS keychain");
        auto store = makePlatformSecretStore();
        if (!store)
            QSKIP("no OS keychain available; the file store is used");
        const QString key = "test." + QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(store->set(key, QString::fromUtf8("v\xc3\xa4lue 1")));
        QCOMPARE(store->get(key), QString::fromUtf8("v\xc3\xa4lue 1"));
        QVERIFY(store->set(key, "two"));
        QCOMPARE(store->get(key), QString("two"));
        QVERIFY(store->remove(key));
        QCOMPARE(store->get(key), QString());
        QVERIFY(store->remove(key)); // removing a missing key is fine
    }
};

QTEST_APPLESS_MAIN(TstSecretStore)
#include "tst_secretstore.moc"
