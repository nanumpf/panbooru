// How the OS keychain and its fallback file work together (src/backend/secretstore_platform.cpp).
//
// The file itself is compiled into this test, for its FallbackSecretStore and the choice of the
// store. It is compiled as on Linux, on macOS too: the "keychain" is then whatever `secret-tool`
// is first in PATH, a script of this test, and the user's keychain can't be reached at all. The
// backend library is static, so its own copy of the file is not linked.

#include "backend/log.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/sourceservice.h"
#include "backendtestutil.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFuture>
#include <QHash>
#include <QProcess>
#include <QPromise>
#include <QScopeGuard>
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
        std::make_unique<FileSecretStore>(dir.path() + "/secrets.json"));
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
                                 std::make_unique<FileSecretStore>(dir.path() + "/secrets.json"));
        QVERIFY(open.set("k", "newest"));
        QCOMPARE(storeAtStart(dir)->get("k"), QString("newest"));
        QCOMPARE(FileSecretStore(dir.path() + "/secrets.json").get("k"), QString());
    }

    // G25: an account is saved, and at the next start the keychain stays locked. Its keys are
    // then unknown, not absent: Settings says so and requests don't go out without them.
    void lockedKeychainAtStartIsNotAnAccountNeverSet()
    {
        QTemporaryDir dir;
        const QDir base(dir.path());
        QVERIFY(base.mkpath("bin") && base.mkpath("tmp"));
        const QString exe = base.filePath("bin/secret-tool");
        QFile script(exe);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(kSecretTool);
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                      QFileDevice::ExeOwner));
        // Only this `secret-tool`, and a data folder that does not count as a test's (those
        // under the temporary folder never use a keychain).
        const QByteArray path = qgetenv("PATH"), tmp = qgetenv("TMPDIR"),
                         forced = qgetenv("PANBOORU_SECRET_BACKEND");
        const auto restore = qScopeGuard([&] {
            qputenv("PATH", path);
            tmp.isNull() ? qunsetenv("TMPDIR") : qputenv("TMPDIR", tmp);
            if (!forced.isNull())
                qputenv("PANBOORU_SECRET_BACKEND", forced);
        });
        qputenv("PATH", QFile::encodeName(base.filePath("bin")));
        qputenv("TMPDIR", QFile::encodeName(base.filePath("tmp")));
        qunsetenv("PANBOORU_SECRET_BACKEND");
        QCOMPARE(QStandardPaths::findExecutable("secret-tool"), exe);

        const DataPaths paths{base.filePath("data"), base.filePath("cache")};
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
        QVERIFY(QFile::exists(base.filePath("bin/item.gelbooru.apiKey"))); // in the "keychain"
        QVERIFY(settingsAtStart(false).value("configured").toBool());

        QFile locked(base.filePath("bin/locked"));
        QVERIFY(locked.open(QIODevice::WriteOnly));
        const QJsonObject settings = settingsAtStart(false);
        QVERIFY2(settings.value("configured").toBool() || settings.value("unavailable").toBool(),
                 "the saved account is shown as never set");

        // Unlocked later: the next look at the settings finds the account again.
        auto store = makeDefaultSecretStore(paths.root);
        QTRY_VERIFY(!store->pending(gelbooru_keys::apiKey));
        QVERIFY(!store->readable(gelbooru_keys::apiKey));
        QVERIFY(locked.remove());
        store->retryUnreadable();
        QTRY_VERIFY(store->readable(gelbooru_keys::apiKey));
        QCOMPARE(store->get(gelbooru_keys::apiKey), QString("KEYFALLBACK1"));
        store.reset();

        // No `secret-tool` at all is "no keychain", whatever was there before.
        QVERIFY(script.remove());
        store = makeDefaultSecretStore(paths.root);
        QTRY_VERIFY(store->readable(gelbooru_keys::apiKey));
    }
};

QTEST_GUILESS_MAIN(TstKeychainFallback)
#include "tst_keychainfallback.moc"
