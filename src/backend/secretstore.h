#pragma once

#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>

namespace panbooru::backend
{

/// Holds secrets (Gelbooru user id and API key). Never logged, never returned to QML.
/// Backends: OS keychain where available (macOS Keychain via `security`, Linux libsecret via
/// `secret-tool`, Android Keystore via JNI), otherwise a 0600 file in the data dir. Hide differences here.
class SecretStore
{
public:
    virtual ~SecretStore() = default;
    virtual bool set(const QString &key, const QString &value) = 0;
    virtual QString get(const QString &key) const = 0;
    virtual bool remove(const QString &key) = 0;

    /// Like `get`, but nothing (instead of "") when the store could not be read: access denied
    /// or cancelled at the keychain prompt, keychain locked, tool timed out. "" means "not set".
    virtual std::optional<QString> read(const QString &key) const { return get(key); }
    /// False while `get(key)` cannot be trusted to mean "not set" (the read is pending or
    /// failed). Callers must then not treat the key as absent, e.g. send unauthenticated.
    virtual bool readable(const QString &) const { return true; }
    /// Retries keys whose read failed (in the background; may show the keychain prompt again).
    virtual void retryUnreadable() {}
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
/// `PANBOORU_SECRET_BACKEND=file` forces the file; data roots under the system temp dir (tests)
/// always use the file so tests never touch the user's keychain.
std::unique_ptr<SecretStore> makeDefaultSecretStore(const QString &dataRoot);

/// In-memory cache over `inner` (what `makeDefaultSecretStore` wraps the keychain in): `preload`
/// keys are read once on a worker thread; a failed read leaves the key unreadable (not "") until
/// `retryUnreadable` succeeds. Exposed for tests.
std::unique_ptr<SecretStore> makeCachedSecretStore(std::unique_ptr<SecretStore> inner,
                                                   QStringList preload);
/// The same over a store built on the loader thread (the keychain probe can block on a prompt,
/// so it never runs on the caller's thread). Writes wait up to 10 s for it.
std::unique_ptr<SecretStore> makeCachedSecretStore(std::function<std::unique_ptr<SecretStore>()> build,
                                                   QStringList preload);

/// The OS keychain store alone, or null when unavailable (probed with a write/read/delete).
std::unique_ptr<SecretStore> makePlatformSecretStore();

} // namespace panbooru::backend
