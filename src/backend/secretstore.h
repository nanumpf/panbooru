#pragma once

#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <functional>
#include <memory>
#include <optional>

class QObject;

namespace panbooru::backend
{

/// Holds secrets (Gelbooru user id and API key). Never logged, never returned to QML.
/// Backends: OS keychain where available (macOS Keychain via `security`, Linux libsecret via
/// `secret-tool`, Android Keystore via JNI), otherwise a 0600 file in the data dir. Hide differences here.
class SecretStore
{
public:
    virtual ~SecretStore() = default;
    /// True on success. An asynchronous store (CachedSecretStore) returns true once the write is
    /// queued; apply() reports the real outcome.
    virtual bool set(const QString &key, const QString &value) = 0;
    virtual QString get(const QString &key) const = 0;
    /// As set(): for an asynchronous store, true means queued.
    virtual bool remove(const QString &key) = 0;

    /// Like `get`, but nothing (instead of "") when the store could not be read: access denied
    /// or cancelled at the keychain prompt, keychain locked, tool timed out. "" means "not set".
    virtual std::optional<QString> read(const QString &key) const { return get(key); }
    /// False while `get(key)` cannot be trusted to mean "not set" (the read is pending or
    /// failed). Callers must then not treat the key as absent, e.g. send unauthenticated.
    virtual bool readable(const QString &) const { return true; }
    /// Retries keys whose read failed (in the background; may show the keychain prompt again).
    /// A keychain behind the cache checks here whether it has been unlocked since.
    virtual void retryUnreadable() {}
    /// Adds `keys` to the keys read ahead (another booru's credentials). The cached store reads
    /// them on its loader thread; until then they are not `readable` and `get` answers "" without
    /// touching the keychain, as for the keys it was built with. Keys already known are skipped.
    virtual void preload(const QStringList &keys) { Q_UNUSED(keys); }
    /// True while a read of `key` is under way on the loader thread (not yet `readable`, not
    /// failed either). Only the cached store ever has pending keys.
    virtual bool pending(const QString &key) const
    {
        Q_UNUSED(key);
        return false;
    }
    /// Calls `done` on `context`'s thread once none of `keys` is `pending` (at once when none is;
    /// never when `context` is gone first). Never reads the keychain on the caller's thread.
    virtual void whenLoaded(const QStringList &keys, QObject *context, std::function<void()> done);

    /// A change of several keys, run as one step: true when it succeeded.
    using Change = std::function<bool(SecretStore &)>;
    /// Runs `change` against this store, then `done(ok)` on `context`'s thread (never when
    /// `context` is gone first; `done` may be empty). Stores whose writes can block (the keychain
    /// behind the cache) run changes in order on a writer thread, so the caller never waits on
    /// the keychain; the default runs it right away. `done` is always called later, never from
    /// within `apply`.
    virtual void apply(Change change, QObject *context, std::function<void(bool ok)> done);
};

/// 0600 JSON file. Also the fallback and the test double.
class FileSecretStore : public SecretStore
{
public:
    explicit FileSecretStore(const QString &path) : m_path(path) {}
    bool set(const QString &key, const QString &value) override;
    QString get(const QString &key) const override;
    bool remove(const QString &key) override;

private:
    QString m_path;
};

/// The platform store with automatic fallback: macOS Keychain (Security.framework), Linux
/// `secret-tool` when installed and working, Android Keystore (org.panbooru.app.SecretVault), otherwise the 0600 file `<dataRoot>/secrets.json`.
/// A value the keychain refuses goes into that file too, and is the one used until the keychain
/// takes a value for its key again. A keychain that is locked at start leaves its keys unreadable;
/// it is told from "no keychain" by its error (macOS) or by `<dataRoot>/keychain-keys`, the names
/// of the keys it holds. A key not named there counts as not set, so its booru is asked without one.
/// `PANBOORU_SECRET_BACKEND=file` forces the file; data roots under the system temp dir (tests)
/// always use the file so tests never touch the user's keychain.
std::unique_ptr<SecretStore> makeDefaultSecretStore(const QString &dataRoot);

/// In-memory cache over `inner` (what `makeDefaultSecretStore` wraps the keychain in): `preload`
/// keys are read once on a worker thread; a failed read leaves the key unreadable (not "") until
/// `retryUnreadable` succeeds. Writes never block the caller: `apply` runs on a writer thread,
/// and `set`/`remove` queue the write there and return true (the cache shows the new value once
/// it reached the keychain; use `apply` to learn whether it did). Exposed for tests.
std::unique_ptr<SecretStore> makeCachedSecretStore(std::unique_ptr<SecretStore> inner,
                                                   QStringList preload);
/// The same over a store built on the loader thread (the keychain probe can block on a prompt,
/// so it never runs on the caller's thread). Queued writes wait up to 10 s for it, then fail.
std::unique_ptr<SecretStore> makeCachedSecretStore(std::function<std::unique_ptr<SecretStore>()> build,
                                                   QStringList preload);

/// The OS keychain store alone, or null when unavailable (probed with a write/read/delete).
std::unique_ptr<SecretStore> makePlatformSecretStore();

} // namespace panbooru::backend
