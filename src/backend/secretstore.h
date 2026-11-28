#pragma once

#include <QString>

namespace panbooru::backend
{

/// Holds secrets (Gelbooru user id and API key). Never logged, never returned to QML.
/// Backends: OS keychain where available (macOS Keychain via `security`, Linux libsecret via
/// `secret-tool`), otherwise a 0600 file in the data dir. Hide differences here.
class SecretStore
{
public:
    virtual ~SecretStore() = default;
    virtual bool set(const QString &key, const QString &value) = 0;
    virtual QString get(const QString &key) const = 0;
    virtual bool remove(const QString &key) = 0;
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

} // namespace panbooru::backend
