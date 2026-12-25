// BoorusController (src/app/booruscontroller.h): the boorus as QML sees them. No URLs, user ids or
// keys ever reach it.

#include "backend/secretstore.h"
#include "backend/source/booruregistry.h"
#include "backend/source/gelbooruclient.h"
#include "backend/net/gelboorufetcher.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"
#include "booruscontroller.h"
#include "settingscontroller.h"
#include "core/booruprofile.h"

#include <QBuffer>
#include <QImage>
#include <QJsonDocument>
#include <QJsonValue>
#include <QMutex>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>
#include <atomic>
#include <optional>

using namespace panbooru;
using namespace panbooru::backend;

namespace
{

// Placeholder values only; never real credentials.
const QString kUser = QStringLiteral("uid8080");
const QString kKey = QStringLiteral("KEYCTRL9z8y7x6w");

core::BooruProfile knownBooru(const QString &id)
{
    for (const core::BooruProfile &p : core::knownBoorus())
        if (p.id == id)
            return p;
    qFatal("unknown booru %s", qPrintable(id));
}

QStringList ids(const QVariantList &list)
{
    QStringList out;
    for (const QVariant &v : list)
        out << v.toMap().value("id").toString();
    return out;
}

QVariantMap byId(const QVariantList &list, const QString &id)
{
    for (const QVariant &v : list)
        if (v.toMap().value("id").toString() == id)
            return v.toMap();
    return {};
}

QByteArray png()
{
    QImage image(32, 32, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return out;
}

void addBooru(TestBackend &tb, const QString &id, const QByteArray &icon = {})
{
    const Result r = tb.run(&BooruRegistry::add, knownBooru(id), icon);
    QVERIFY2(r.ok, qPrintable(r.message));
}

void storeKey(TestBackend &tb, const QString &id)
{
    const BooruSecretKeys keys = secretKeys(id);
    const bool stored = awaitReply([&](Reply reply) {
                            tb.backend->secrets().apply(
                                [keys](SecretStore &s) {
                                    return s.set(keys.userId, kUser) && s.set(keys.apiKey, kKey);
                                },
                                tb.backend.get(),
                                [reply](bool ok) {
                                    reply(ok ? Result::success() : Result::internal("no"));
                                });
                        })
                            .ok;
    QVERIFY(stored);
    tb.svc<BooruRegistry>()->credentialsChanged();
}

} // namespace

class TstBoorusController : public QObject
{
    Q_OBJECT

private slots:
    void listsEveryBooru()
    {
        TestBackend tb;
        addBooru(tb, "safebooru.org", png());
        addBooru(tb, "rule34.xxx");
        BoorusController c(tb.backend.get());
        QCOMPARE(ids(c.boorus()), (QStringList{"gelbooru", "safebooru.org", "rule34.xxx"}));
        const QVariantMap gel = byId(c.boorus(), "gelbooru");
        QCOMPARE(gel.value("name").toString(), QString("Gelbooru"));
        QVERIFY(gel.value("isDefault").toBool());
        QVERIFY(!gel.value("removable").toBool());
        QVERIFY(gel.value("icon").toString().isEmpty());
        const QVariantMap safe = byId(c.boorus(), "safebooru.org");
        QCOMPARE(safe.value("name").toString(), QString("Safebooru"));
        QVERIFY(safe.value("enabled").toBool());
        QVERIFY(!safe.value("isDefault").toBool());
        QVERIFY(safe.value("removable").toBool());
        QVERIFY(!safe.value("needsKey").toBool());
        QVERIFY(!safe.value("configured").toBool());
        QVERIFY(safe.value("icon").toString().startsWith("image://booru/safebooru.org?r="));
        QVERIFY(byId(c.boorus(), "rule34.xxx").value("needsKey").toBool());
        QCOMPARE(c.defaultBooru(), QString("gelbooru"));
        QCOMPARE(c.entry("safebooru.org").value("name").toString(), QString("Safebooru"));
        QVERIFY(c.entry("nowhere.net").isEmpty());
    }

    void listsOnlyUsable()
    {
        TestBackend tb;
        addBooru(tb, "safebooru.org");
        addBooru(tb, "rule34.xxx"); // needs a key, none stored
        addBooru(tb, "xbooru.com");
        BoorusController c(tb.backend.get());
        QSignalSpy changed(&c, &BoorusController::boorusChanged);
        QCOMPARE(ids(c.usable()), (QStringList{"gelbooru", "safebooru.org", "xbooru.com"}));
        const QVariantMap usable = byId(c.usable(), "safebooru.org");
        QCOMPARE(QStringList(usable.keys()), (QStringList{"icon", "id", "name"}));

        // Switched off: gone from `usable`, still in `boorus` and `entry`.
        c.setEnabled("xbooru.com", false);
        QTRY_VERIFY(!ids(c.usable()).contains("xbooru.com"));
        QVERIFY(ids(c.boorus()).contains("xbooru.com"));
        QVERIFY(!byId(c.boorus(), "xbooru.com").value("enabled").toBool());
        QCOMPARE(c.entry("xbooru.com").value("name").toString(), QString("Xbooru"));

        // A key makes rule34.xxx usable.
        storeKey(tb, "rule34.xxx");
        QTRY_VERIFY(ids(c.usable()).contains("rule34.xxx"));
        QVERIFY(byId(c.boorus(), "rule34.xxx").value("configured").toBool());
        QVERIFY(changed.count() > 0);

        // The default moves; the old one becomes removable.
        c.setDefault("safebooru.org");
        QTRY_COMPARE(c.defaultBooru(), QString("safebooru.org"));
        QVERIFY(!byId(c.boorus(), "safebooru.org").value("removable").toBool());
        QVERIFY(!byId(c.boorus(), "gelbooru").value("removable").toBool());

        c.remove("xbooru.com");
        QTRY_VERIFY(!ids(c.boorus()).contains("xbooru.com"));
    }

    void failuresAreReported()
    {
        TestBackend tb;
        BoorusController c(tb.backend.get());
        QSignalSpy failed(&c, &BoorusController::failed);
        c.remove("gelbooru");
        QTRY_COMPARE(failed.count(), 1);
        const QString message = failed.first().first().toString();
        QVERIFY(!message.isEmpty());
        QVERIFY(!message.contains(QChar(0x00B7)));
        c.setEnabled("gelbooru", false); // the default
        QTRY_COMPARE(failed.count(), 2);
        c.add("192.168.0.1", {}, {});
        QTRY_COMPARE(failed.count(), 3);
        QVERIFY(!c.busy());
    }

    void asksForTheKey()
    {
        TestBackend tb;
        FakeHttpServer server([](const FakeRequest &) {
            FakeResponse r;
            r.status = 200;
            r.body = "<?xml version=\"1.0\"?><error>Missing authentication.</error>";
            return r;
        });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("api.rule34.xxx", QUrl(server.baseUrl()));
        BoorusController c(tb.backend.get());
        QSignalSpy keyRequired(&c, &BoorusController::keyRequired);
        QSignalSpy failed(&c, &BoorusController::failed);
        QSignalSpy busy(&c, &BoorusController::busyChanged);
        c.add("https://rule34.xxx/", {}, {});
        QVERIFY(c.busy());
        // A second add while the first runs is refused at once.
        c.add("https://safebooru.org/", {}, {});
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.takeFirst().first().toString(),
                 QString("Another booru is still being added"));
        QTRY_COMPARE(keyRequired.count(), 1);
        QCOMPARE(failed.count(), 0);
        QVERIFY(!c.busy());
        QCOMPARE(busy.count(), 2);
        // With a key typed, the refusal is a message.
        c.add("https://rule34.xxx/", kUser, "WRONGKEY");
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(keyRequired.count(), 1);
        QVERIFY(!failed.first().first().toString().contains("WRONGKEY"));
        QVERIFY(!ids(c.boorus()).contains("rule34.xxx"));
    }

    void addWithoutBackendFails()
    {
        BoorusController c(static_cast<QObject *>(nullptr));
        QSignalSpy failed(&c, &BoorusController::failed);
        c.add("safebooru.org", {}, {});
        QCOMPARE(failed.count(), 1);
        QVERIFY(!failed.first().first().toString().isEmpty());
        QVERIFY(!c.busy());
    }

    void followsSafeMode()
    {
        TestBackend tb;
        addBooru(tb, "safebooru.org");
        addBooru(tb, "xbooru.com"); // no rating:general
        BoorusController c(tb.backend.get());
        QCOMPARE(ids(c.usable()), (QStringList{"gelbooru", "safebooru.org", "xbooru.com"}));
        QSignalSpy changed(&c, &BoorusController::boorusChanged);
        tb.backend->setSafeMode(true);
        QVERIFY(changed.count() > 0);
        QCOMPARE(ids(c.usable()), (QStringList{"gelbooru"})); // a safe workspace: Gelbooru only
        QVERIFY(c.gelbooruOnly());
        QVERIFY(ids(c.boorus()).contains("xbooru.com"));
        // A default that isn't usable in the safe workspace gives way to the first usable one.
        tb.backend->setSafeMode(false);
        c.setDefault("xbooru.com");
        QTRY_COMPARE(c.defaultBooru(), QString("xbooru.com"));
        tb.backend->setSafeMode(true);
        QCOMPARE(c.defaultBooru(), QString("gelbooru"));
        tb.backend->setSafeMode(false);
        QCOMPARE(ids(c.usable()), (QStringList{"gelbooru", "safebooru.org", "xbooru.com"}));
        QVERIFY(!c.gelbooruOnly());
    }

    void neverExposesCredentials()
    {
        TestBackend tb;
        addBooru(tb, "rule34.xxx");
        storeKey(tb, "rule34.xxx");
        {
            // Gelbooru's own key too.
            const bool ok = awaitReply([&](Reply reply) {
                                tb.backend->secrets().apply(
                                    [](SecretStore &s) {
                                        return s.set(gelbooru_keys::userId, kUser) &&
                                               s.set(gelbooru_keys::apiKey, kKey);
                                    },
                                    tb.backend.get(), [reply](bool ok) {
                                        reply(ok ? Result::success() : Result::internal("no"));
                                    });
                            }).ok;
            QVERIFY(ok);
            tb.svc<BooruRegistry>()->credentialsChanged();
        }
        BoorusController c(tb.backend.get());
        QTRY_VERIFY(byId(c.boorus(), "rule34.xxx").value("configured").toBool());
        QVERIFY(byId(c.boorus(), "gelbooru").value("configured").toBool());
        QCOMPARE(byId(c.boorus(), "rule34.xxx").value("configured").typeId(), QMetaType::Bool);

        const QByteArray all =
            QJsonDocument::fromVariant(QVariantMap{{"boorus", c.boorus()},
                                                   {"usable", c.usable()},
                                                   {"default", c.defaultBooru()},
                                                   {"entry", c.entry("rule34.xxx")},
                                                   {"gelbooru", c.entry("gelbooru")}})
                .toJson();
        for (const QString &secret : {kUser, kKey})
            QVERIFY2(!all.contains(secret.toUtf8()), "a credential reached QML");
        for (const char *leak :
             {"api.rule34.xxx", "https:", "http:", "favicon", "userId", "apiKey"})
            QVERIFY2(!all.contains(leak), leak);
        // Only the documented fields.
        QCOMPARE(QStringList(byId(c.boorus(), "rule34.xxx").keys()),
                 (QStringList{"configured", "enabled", "icon", "id", "isDefault", "name",
                              "needsKey", "removable"}));
        QCOMPARE(QStringList(c.entry("rule34.xxx").keys()), (QStringList{"icon", "id", "name"}));
    }

    void credentialsPerBooru()
    {
        // Settings' credential fields work on one booru each (SettingsController::booru).
        TestBackend tb;
        addBooru(tb, "rule34.xxx");
        storeKey(tb, "rule34.xxx");
        SettingsController rule34(tb.backend.get());
        QCOMPARE(rule34.booru(), QString("gelbooru"));
        rule34.setBooru("rule34.xxx");
        SettingsController gelbooru(tb.backend.get());
        rule34.refresh();
        gelbooru.refresh();
        QTRY_VERIFY(rule34.configured());
        QVERIFY(!gelbooru.configured());
        QSignalSpy cleared(&rule34, &SettingsController::cleared);
        rule34.clear();
        QVERIFY(rule34.saving());
        QTRY_COMPARE(cleared.count(), 1);
        QVERIFY(!rule34.configured());
        QVERIFY(tb.backend->secrets().get(secretKeys("rule34.xxx").apiKey).isEmpty());
        // An unknown booru fails the check and stores nothing.
        SettingsController nowhere(tb.backend.get());
        nowhere.setBooru("nowhere.net");
        QSignalSpy failed(&nowhere, &SettingsController::validationFailed);
        nowhere.validate(kUser, kKey);
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(!nowhere.validating());
        QVERIFY(tb.backend->secrets().get(secretKeys("nowhere.net").apiKey).isEmpty());
    }

    // G14: a booru that was already off at start. Listing it must not read its keys from the
    // keychain on this (the GUI) thread, where an access prompt would freeze the window.
    void switchedOffBooruIsListedWithoutAKeychainReadHere()
    {
        struct Reads {
            QMutex mutex;
            QThread *caller = QThread::currentThread();
            QStringList onCaller;
        };
        struct Keychain : FileSecretStore {
            using FileSecretStore::FileSecretStore;
            std::shared_ptr<Reads> reads;
            QString get(const QString &k) const override
            {
                const QMutexLocker lock(&reads->mutex);
                if (QThread::currentThread() == reads->caller)
                    reads->onCaller << k;
                return FileSecretStore::get(k);
            }
        };
        QTemporaryDir dir;
        const DataPaths paths{dir.path() + "/data", dir.path() + "/cache"};
        const QString file = dir.path() + "/keychain.json";
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QString err;
        {
            auto store = std::make_unique<FileSecretStore>(file);
            QVERIFY(store->set(keys.userId, kUser) && store->set(keys.apiKey, kKey));
            Backend backend(paths, std::move(store));
            QVERIFY2(backend.open(&err), qPrintable(err));
            waitForBoorus(backend);
            QVERIFY(runOn(backend, &BooruRegistry::add, knownBooru("rule34.xxx"), QByteArray()).ok);
            QVERIFY(runOn(backend, &BooruRegistry::setEnabled, QString("rule34.xxx"), false).ok);
        }

        // The next start, with the store the app uses in front of the keychain.
        auto keychain = std::make_unique<Keychain>(file);
        const auto reads = std::make_shared<Reads>();
        keychain->reads = reads;
        Backend backend(paths, makeCachedSecretStore(std::unique_ptr<SecretStore>(std::move(keychain)),
                                                     {gelbooru_keys::userId, gelbooru_keys::apiKey,
                                                      gelbooru_keys::validated}));
        QVERIFY2(backend.open(&err), qPrintable(err));
        waitForBoorus(backend);
        QTRY_VERIFY(backend.secrets().readable(gelbooru_keys::apiKey));
        BoorusController c(&backend);
        QVERIFY(!byId(c.boorus(), "rule34.xxx").value("enabled").toBool());
        const QMutexLocker lock(&reads->mutex);
        QCOMPARE(reads->onCaller.join(" "), QString());
    }

    // G25: the keychain was locked at start. Once it is unlocked, asking for the settings once
    // brings the booru back everywhere, without another change of the boorus.
    void unlockedKeychainBringsTheBooruBack()
    {
        struct Keychain : FileSecretStore {
            using FileSecretStore::FileSecretStore;
            std::shared_ptr<std::atomic<bool>> locked;
            std::optional<QString> read(const QString &k) const override
            {
                return *locked ? std::nullopt : FileSecretStore::read(k);
            }
        };
        QTemporaryDir dir;
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        auto keychain = std::make_unique<Keychain>(dir.path() + "/keychain.json");
        QVERIFY(keychain->set(keys.userId, kUser) && keychain->set(keys.apiKey, kKey));
        const auto locked = std::make_shared<std::atomic<bool>>(true);
        keychain->locked = locked;
        Backend backend({dir.path() + "/data", dir.path() + "/cache"},
                        makeCachedSecretStore(std::unique_ptr<SecretStore>(std::move(keychain)),
                                              {gelbooru_keys::userId, gelbooru_keys::apiKey,
                                               gelbooru_keys::validated}));
        QString err;
        QVERIFY2(backend.open(&err), qPrintable(err));
        waitForBoorus(backend);
        QVERIFY(runOn(backend, &BooruRegistry::add, knownBooru("rule34.xxx"), QByteArray()).ok);
        BoorusController c(&backend);
        QTRY_VERIFY(!ids(c.usable()).contains("rule34.xxx"));
        QVERIFY(!byId(c.boorus(), "rule34.xxx").value("configured").toBool());

        *locked = false;
        SettingsController settings(&backend);
        settings.setBooru("rule34.xxx"); // asks for them, as opening Settings does
        // `usable` may say so earlier: it counts keys that are being read.
        QTRY_VERIFY(byId(c.boorus(), "rule34.xxx").value("configured").toBool());
        QVERIFY(ids(c.usable()).contains("rule34.xxx"));
    }
};

QTEST_MAIN(TstBoorusController)
#include "tst_booruscontroller.moc"
