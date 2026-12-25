// How the OS keychain and its fallback file work together (src/backend/secretstore_platform.cpp).
//
// The file itself is compiled into this test, for its FallbackSecretStore and the choice of the
// store. It is compiled as on Linux, on macOS too: the "keychain" is then whatever `secret-tool`
// is first in PATH, a script of this test, and the user's keychain can't be reached at all. The
// backend library is static, so its own copy of the file is not linked.

#include "backend/log.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/sourceservice.h"
#include "backendtestutil.h"
#include "core/postkey.h"
#include "fakehttpserver.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QHash>
#include <QProcess>
#include <QPromise>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>
#include <QWaitCondition>
#include <QtTest>

// Every Qt header the file needs is in by now, so this changes only the file.
#undef Q_OS_MACOS
#include "backend/secretstore_platform.cpp"

using namespace panbooru::backend;

namespace
{

/// A keychain, kept in a file, that refuses changes of what it holds (Deny, or Cancel, at the
/// prompt macOS shows when a rebuilt app touches an item).
struct RefusingKeychain : FileSecretStore {
    using FileSecretStore::FileSecretStore;
    bool set(const QString &k, const QString &v) override
    {
        return get(k).isEmpty() && FileSecretStore::set(k, v);
    }
    bool remove(const QString &k) override { return get(k).isEmpty(); }
};

/// The app's store over that keychain, as makeDefaultSecretStore builds it at each start.
std::unique_ptr<SecretStore> storeAtStart(const QTemporaryDir &dir)
{
    return std::make_unique<FallbackSecretStore>(
        std::make_unique<RefusingKeychain>(dir.path() + "/keychain.json"),
        std::make_unique<FileSecretStore>(dir.path() + "/secrets.json"),
        std::make_unique<HeldKeys>(dir.path() + "/keychain-keys"));
}

/// `secret-tool` over the folder it is in: one file per account, and while `locked` exists every
/// call fails as with a keyring whose unlock prompt was dismissed.
const QByteArray kSecretTool =
    "#!/bin/sh\n"
    "dir=$(/usr/bin/dirname \"$0\")\n"
    "for account; do :; done\n" // the last argument
    "if [ -e \"$dir/locked\" ]; then\n"
    "  [ \"$1\" = lookup ] || echo 'Cannot create an item in a locked collection' >&2\n"
    "  exit 1\n"
    "fi\n"
    "case \"$1\" in\n"
    "  store) /bin/cat > \"$dir/item.$account\" ;;\n"
    "  lookup) [ -e \"$dir/item.$account\" ] && /bin/cat \"$dir/item.$account\" ;;\n"
    "  clear) /bin/rm -f \"$dir/item.$account\" ;;\n"
    "  *) exit 1 ;;\n"
    "esac\n";

/// A system whose only keychain is that script, with a data folder that does not count as a test's
/// (those under the temporary folder never use a keychain). Puts the environment back at the end.
class KeyringSystem
{
public:
    KeyringSystem()
    {
        QFile script(file("bin/secret-tool"));
        if (!base().mkpath("bin") || !base().mkpath("tmp") || !script.open(QIODevice::WriteOnly) ||
            script.write(kSecretTool) < 0 ||
            !script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                   QFileDevice::ExeOwner))
            qFatal("no secret-tool script");
        script.close();
        qputenv("PATH", QFile::encodeName(file("bin")));
        qputenv("TMPDIR", QFile::encodeName(file("tmp")));
        qunsetenv("PANBOORU_SECRET_BACKEND");
        if (QStandardPaths::findExecutable("secret-tool") != file("bin/secret-tool"))
            qFatal("another secret-tool would be used");
    }
    ~KeyringSystem()
    {
        qputenv("PATH", m_path);
        m_tmp.isNull() ? qunsetenv("TMPDIR") : qputenv("TMPDIR", m_tmp);
        if (!m_forced.isNull())
            qputenv("PANBOORU_SECRET_BACKEND", m_forced);
    }
    QString file(const QString &name) const { return base().filePath(name); }
    DataPaths paths() const { return {file("data"), file("cache")}; }
    void lock()
    {
        if (QFile f(file("bin/locked")); !f.open(QIODevice::WriteOnly))
            qFatal("not locked");
    }
    void unlock()
    {
        if (!QFile::remove(file("bin/locked")))
            qFatal("not unlocked");
    }

private:
    QDir base() const { return QDir(m_dir.path()); }

    QTemporaryDir m_dir;
    const QByteArray m_path = qgetenv("PATH"), m_tmp = qgetenv("TMPDIR"),
                     m_forced = qgetenv("PANBOORU_SECRET_BACKEND");
};

/// Whether a booru's key pair is known to be not set, once read: requests then go out without it.
bool knownAbsent(SecretStore &store, const QString &booru)
{
    const BooruSecretKeys keys = secretKeys(booru);
    store.preload({keys.userId, keys.apiKey});
    if (!QTest::qWaitFor([&] { return !store.pending(keys.userId) && !store.pending(keys.apiKey); },
                         20000))
        qFatal("the keys were never read");
    return store.readable(keys.userId) && store.readable(keys.apiKey) &&
           store.get(keys.userId).isEmpty() && store.get(keys.apiKey).isEmpty();
}

} // namespace

class TstKeychainFallback : public QObject
{
    Q_OBJECT
private slots:
    // G18: a key the keychain would not delete is still there, so removing it did not succeed.
    void refusedDeleteIsNotReportedAsDone()
    {
        QTemporaryDir dir;
        auto store = storeAtStart(dir);
        QVERIFY(store->set("k", "secret"));
        const bool removed = store->remove("k");
        const QString left = storeAtStart(dir)->get("k"); // what the next start reads
        QVERIFY2(!removed || left.isEmpty(), "remove() said the key is gone, but it is not");
    }

    // G19: a new key the keychain would not take goes into the file and is the one in use after
    // the next start. It never gives way to the old one unsaid.
    void savedKeyIsTheOneReadAtTheNextStart()
    {
        QTemporaryDir dir;
        auto store = storeAtStart(dir);
        QVERIFY(store->set("k", "old"));
        const bool saved = store->set("k", "new");
        QVERIFY(saved);
        QCOMPARE(storeAtStart(dir)->get("k"), QString("new"));
        QCOMPARE(storeAtStart(dir)->read("k").value_or(""), QString("new"));

        // Once the keychain takes a value again, that one counts and the file has none.
        FallbackSecretStore open(std::make_unique<FileSecretStore>(dir.path() + "/keychain.json"),
                                 std::make_unique<FileSecretStore>(dir.path() + "/secrets.json"),
                                 std::make_unique<HeldKeys>(dir.path() + "/keychain-keys"));
        QVERIFY(open.set("k", "newest"));
        QCOMPARE(storeAtStart(dir)->get("k"), QString("newest"));
        QCOMPARE(FileSecretStore(dir.path() + "/secrets.json").get("k"), QString());
    }

    // G25: an account is saved, and at the next start the keychain stays locked. Its keys are
    // then unknown, not absent: Settings says so and requests don't go out without them.
    void lockedKeychainAtStartIsNotAnAccountNeverSet()
    {
        KeyringSystem system;
        const DataPaths paths = system.paths();
        const auto settingsAtStart = [&](bool save) {
            Backend backend(paths, makeDefaultSecretStore(paths.root));
            QString err;
            if (!backend.open(&err))
                qFatal("backend open failed: %s", qPrintable(err));
            waitForBoorus(backend);
            if (save) {
                const Result r = runOn(backend, &SourceService::saveSettings, QString("4242"),
                                       QString("KEYFALLBACK1"));
                if (!r.ok)
                    qFatal("not saved: %s", qPrintable(r.message));
            }
            SecretStore &secrets = backend.secrets();
            if (!QTest::qWaitFor([&] { return !secrets.pending(gelbooru_keys::userId) &&
                                              !secrets.pending(gelbooru_keys::apiKey); }, 20000))
                qFatal("the keys were never read");
            return runOn(backend, &SourceService::settings).data.toObject();
        };
        QVERIFY(settingsAtStart(true).value("configured").toBool());
        QVERIFY(QFile::exists(system.file("bin/item.gelbooru.apiKey"))); // in the "keychain"
        QVERIFY(settingsAtStart(false).value("configured").toBool());

        system.lock();
        const QJsonObject settings = settingsAtStart(false);
        QVERIFY2(settings.value("configured").toBool() || settings.value("unavailable").toBool(),
                 "the saved account is shown as never set");

        // Unlocked later: the next look at the settings finds the account again.
        auto store = makeDefaultSecretStore(paths.root);
        QTRY_VERIFY(!store->pending(gelbooru_keys::apiKey));
        QVERIFY(!store->readable(gelbooru_keys::apiKey));
        system.unlock();
        store->retryUnreadable();
        QTRY_VERIFY(store->readable(gelbooru_keys::apiKey));
        QCOMPARE(store->get(gelbooru_keys::apiKey), QString("KEYFALLBACK1"));
        store.reset();

        // No `secret-tool` at all is "no keychain", whatever was there before.
        QVERIFY(QFile::remove(system.file("bin/secret-tool")));
        store = makeDefaultSecretStore(paths.root);
        QTRY_VERIFY(store->readable(gelbooru_keys::apiKey));
    }

    // G25: without a saved account a locked keychain hides nothing, so requests still go out.
    void lockedKeychainWithoutAnAccountStopsNoRequest()
    {
        KeyringSystem system;
        const auto searchAtStart = [&] {
            FakeHttpServer server([](const FakeRequest &) {
                return FakeResponse::json(200, R"({"@attributes":{"count":0},"post":[]})");
            });
            Backend backend(system.paths(), makeDefaultSecretStore(system.paths().root));
            QString err;
            if (!backend.open(&err))
                qFatal("backend open failed: %s", qPrintable(err));
            waitForBoorus(backend);
            qobject_cast<GelbooruFetcher *>(backend.fetcher())
                ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
            const Result r =
                runOn(backend, &SourceService::searchOn, panbooru::core::kGelbooru, QString("a"),
                      QStringList(), qint64(0),
                      std::optional<panbooru::core::BlacklistList>(panbooru::core::BlacklistList()));
            return r.ok && !server.requests().isEmpty();
        };
        QVERIFY(searchAtStart());
        system.lock();
        QVERIFY(searchAtStart());
        system.unlock();

        // Nor does one account hide that another booru has none.
        const QString root = system.paths().root;
        const auto save = [](SecretStore &s, bool stored) {
            return awaitReply([&](Reply reply) {
                       s.apply(
                           [stored](SecretStore &in) {
                               const BooruSecretKeys keys = secretKeys(panbooru::core::kGelbooru);
                               return stored ? in.set(keys.userId, "4242") &&
                                                   in.set(keys.apiKey, "KEYFALLBACK2")
                                             : in.remove(keys.userId) && in.remove(keys.apiKey);
                           },
                           qApp, [reply](bool ok) {
                               reply(ok ? Result::success() : Result::internal("no"));
                           });
                   }).ok;
        };
        QVERIFY(save(*makeDefaultSecretStore(root), true));
        system.lock();
        auto store = makeDefaultSecretStore(root);
        QVERIFY(!knownAbsent(*store, "gelbooru"));
        QVERIFY(!store->readable(gelbooru_keys::apiKey));
        QVERIFY(knownAbsent(*store, "safebooru.org"));

        // A removed account is no account.
        system.unlock();
        QVERIFY(save(*makeDefaultSecretStore(root), false));
        system.lock();
        store = makeDefaultSecretStore(root);
        QVERIFY(knownAbsent(*store, "gelbooru"));
    }

    // G25b: `lookup` answers "not found" for a locked keyring too. One that locks while the app runs
    // does not turn an account it holds into one never set, now or at the next start.
    void keyringLockedLaterStillHoldsItsKeys()
    {
        KeyringSystem system;
        const QString root = system.paths().root;
        const BooruSecretKeys keys = secretKeys("safebooru.org");
        const auto change = [](SecretStore &store, SecretStore::Change change) {
            return awaitReply([&](Reply reply) {
                       store.apply(std::move(change), qApp, [reply](bool ok) {
                           reply(ok ? Result::success() : Result::internal("no"));
                       });
                   }).ok;
        };
        QVERIFY(change(*makeDefaultSecretStore(root), [keys](SecretStore &in) {
            return in.set(keys.userId, "4242") && in.set(keys.apiKey, "KEYFALLBACK3");
        }));
        auto store = makeDefaultSecretStore(root);
        QVERIFY(knownAbsent(*store, "gelbooru")); // the keyring is open: this one has no account
        system.lock();
        QVERIFY(!knownAbsent(*store, "safebooru.org"));
        QVERIFY(!store->readable(keys.userId) && !store->readable(keys.apiKey));
        store = makeDefaultSecretStore(root);
        QVERIFY(!knownAbsent(*store, "safebooru.org"));

        // Deleted outside the app, it is gone.
        system.unlock();
        QVERIFY(QFile::remove(system.file("bin/item." + keys.userId)) &&
                QFile::remove(system.file("bin/item." + keys.apiKey)));
        store = makeDefaultSecretStore(root);
        QVERIFY(knownAbsent(*store, "safebooru.org"));
    }

    // A read that began before the key was stored or removed doesn't undo what is known since.
    void readDuringAChangeDoesNotNoteTheOldValue()
    {
        QTemporaryDir dir;
        HeldKeys held(dir.path() + "/keychain-keys");
        int since = held.changes();
        held.changed("k", true);
        held.seen("k", false, since);
        QVERIFY(held.contains("k"));
        since = held.changes();
        held.changed("k", false);
        held.seen("k", true, since);
        QVERIFY(held.isEmpty());
        held.seen("k", true, held.changes());
        QVERIFY(HeldKeys(dir.path() + "/keychain-keys").contains("k"));
    }

    // G25: an account from before the names were kept is noted by the first start that reads it.
    void accountOfAnEarlierVersionIsNotedWhenRead()
    {
        KeyringSystem system;
        for (const QString &key : {gelbooru_keys::userId, gelbooru_keys::apiKey}) {
            QFile item(system.file("bin/item." + key));
            QVERIFY(item.open(QIODevice::WriteOnly) && item.write("old") == 3);
        }
        QVERIFY(!knownAbsent(*makeDefaultSecretStore(system.paths().root), "gelbooru"));
        system.lock();
        auto store = makeDefaultSecretStore(system.paths().root);
        QVERIFY(!knownAbsent(*store, "gelbooru"));
        QVERIFY(!store->readable(gelbooru_keys::apiKey));
    }
};

QTEST_GUILESS_MAIN(TstKeychainFallback)
#include "tst_keychainfallback.moc"
