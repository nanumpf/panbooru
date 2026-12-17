#include "backend/secretstore.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>
#include <atomic>
#include <optional>
#include <thread>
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

    void slowKeychainProbeDoesNotBlockConstruction()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        QElapsedTimer t;
        t.start();
        auto store = makeCachedSecretStore(
            [path]() -> std::unique_ptr<SecretStore> {
                QThread::msleep(400); // a keychain probe waiting on an access prompt
                return std::make_unique<FileSecretStore>(path);
            },
            {"k"});
        QVERIFY(t.elapsed() < 200);
        QVERIFY(!store->readable("k")); // still loading: not "absent"
        QVERIFY(store->set("k", "v"));  // queued: the writer waits for the store
        for (int i = 0; i < 100 && store->get("k") != QLatin1String("v"); ++i)
            QThread::msleep(10);
        QCOMPARE(store->get("k"), QString("v"));
        QCOMPARE(FileSecretStore(path).get("k"), QString("v"));
        for (int i = 0; i < 100 && !store->readable("k"); ++i)
            QThread::msleep(10);
        QVERIFY(store->readable("k"));
    }
    // Bug hunt F3: a write must not block the caller (the GUI thread, where SourceService runs)
    // while the keychain probe is still pending, e.g. on an unanswered access prompt.
    void writeDoesNotWaitForPendingKeychainProbe()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        auto prompt = std::make_shared<QSemaphore>(0);
        auto store = makeCachedSecretStore(
            [path, prompt]() -> std::unique_ptr<SecretStore> {
                prompt->acquire(); // the user has not answered the keychain prompt yet
                return std::make_unique<FileSecretStore>(path);
            },
            {"gelbooru.userId"});
        // The user answers after 1 s (bounded so the test ends even when set() blocks).
        std::thread answer([prompt] {
            QThread::msleep(1000);
            prompt->release();
        });
        QElapsedTimer t;
        t.start();
        store->set("gelbooru.userId", "42");
        const qint64 blocked = t.elapsed();
        answer.join();
        QVERIFY2(blocked < 50, qPrintable(QString("set() blocked the caller for %1 ms").arg(blocked)));
    }

    // Bug hunt F3: the keychain write itself also runs on the caller's thread.
    void writeDoesNotBlockOnSlowKeychain()
    {
        class SlowStore : public FileSecretStore
        {
        public:
            using FileSecretStore::FileSecretStore;
            bool set(const QString &k, const QString &v) override
            {
                QThread::msleep(500); // SecItemUpdate waiting on an access prompt
                return FileSecretStore::set(k, v);
            }
        };
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        auto store = makeCachedSecretStore(std::unique_ptr<SecretStore>(std::make_unique<SlowStore>(path)),
                                           {"gelbooru.userId"});
        for (int i = 0; i < 100 && !store->readable("gelbooru.userId"); ++i)
            QThread::msleep(10);
        QElapsedTimer t;
        t.start();
        store->set("gelbooru.userId", "42");
        const qint64 blocked = t.elapsed();
        QVERIFY2(blocked < 50, qPrintable(QString("set() blocked the caller for %1 ms").arg(blocked)));
    }

    // Keys preloaded later (another booru's) behave like the ones given at construction: the
    // caller never reads the keychain, and they are unreadable, not "not set", until loaded.
    void preloadReadsOnTheLoaderThread()
    {
        struct ThreadCheckingStore : FileSecretStore {
            using FileSecretStore::FileSecretStore;
            std::shared_ptr<std::atomic<bool>> readOnCaller;
            std::thread::id caller;
            std::optional<QString> read(const QString &k) const override
            {
                if (std::this_thread::get_id() == caller)
                    readOnCaller->store(true);
                QThread::msleep(200); // an access prompt
                return FileSecretStore::get(k);
            }
            QString get(const QString &k) const override { return read(k).value_or(QString()); }
        };
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        QVERIFY(FileSecretStore(path).set("booru.rule34.xxx.userId", "7"));
        auto inner = std::make_unique<ThreadCheckingStore>(path);
        auto readOnCaller = std::make_shared<std::atomic<bool>>(false);
        inner->readOnCaller = readOnCaller;
        inner->caller = std::this_thread::get_id();
        auto store = makeCachedSecretStore(std::unique_ptr<SecretStore>(std::move(inner)),
                                           {"gelbooru.userId"});
        QTRY_VERIFY(store->readable("gelbooru.userId"));

        const QStringList keys{"booru.rule34.xxx.userId", "booru.rule34.xxx.apiKey"};
        store->preload(keys);
        QVERIFY(!store->readable("booru.rule34.xxx.userId"));
        QElapsedTimer t;
        t.start();
        QCOMPARE(store->get("booru.rule34.xxx.userId"), QString()); // not loaded yet
        QVERIFY(t.elapsed() < 180);
        QTRY_VERIFY(store->readable("booru.rule34.xxx.userId"));
        QTRY_VERIFY(store->readable("booru.rule34.xxx.apiKey"));
        QCOMPARE(store->get("booru.rule34.xxx.userId"), QString("7"));
        QCOMPARE(store->get("booru.rule34.xxx.apiKey"), QString());
        store->preload(keys); // again: nothing to do, nothing becomes unreadable
        QVERIFY(store->readable("booru.rule34.xxx.userId"));
        QVERIFY(!readOnCaller->load());
    }

    // A preload while the keychain probe is still pending waits for it instead of building a
    // second store.
    void preloadDuringPendingProbe()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        QVERIFY(FileSecretStore(path).set("booru.x.org.apiKey", "k"));
        auto prompt = std::make_shared<QSemaphore>(0);
        auto builds = std::make_shared<std::atomic<int>>(0);
        auto store = makeCachedSecretStore(
            [path, prompt, builds]() -> std::unique_ptr<SecretStore> {
                ++*builds;
                prompt->acquire();
                return std::make_unique<FileSecretStore>(path);
            },
            {"gelbooru.userId"});
        store->preload({"booru.x.org.apiKey"});
        QVERIFY(!store->readable("booru.x.org.apiKey"));
        prompt->release(2);
        QTRY_VERIFY(store->readable("booru.x.org.apiKey"));
        QTRY_VERIFY(store->readable("gelbooru.userId")); // its own loader, after the same build
        QCOMPARE(store->get("booru.x.org.apiKey"), QString("k"));
        QCOMPARE(builds->load(), 1);
    }

    // A preloaded key whose read failed is retried like the others.
    void preloadedKeyIsRetried()
    {
        struct PromptStore : FileSecretStore {
            using FileSecretStore::FileSecretStore;
            std::shared_ptr<std::atomic<bool>> allow;
            std::optional<QString> read(const QString &k) const override
            {
                if (!allow->load())
                    return std::nullopt;
                return FileSecretStore::get(k);
            }
        };
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        QVERIFY(FileSecretStore(path).set("booru.x.org.userId", "9"));
        auto allow = std::make_shared<std::atomic<bool>>(true);
        auto inner = std::make_unique<PromptStore>(path);
        inner->allow = allow;
        auto store = makeCachedSecretStore(std::unique_ptr<SecretStore>(std::move(inner)),
                                           {"gelbooru.userId"});
        QTRY_VERIFY(store->readable("gelbooru.userId"));
        allow->store(false);
        store->preload({"booru.x.org.userId"});
        QTest::qWait(50);
        QVERIFY(!store->readable("booru.x.org.userId"));
        allow->store(true);
        store->retryUnreadable();
        QTRY_VERIFY(store->readable("booru.x.org.userId"));
        QCOMPARE(store->get("booru.x.org.userId"), QString("9"));
    }
};

QTEST_GUILESS_MAIN(TstSecretStore)
#include "tst_secretstore.moc"
