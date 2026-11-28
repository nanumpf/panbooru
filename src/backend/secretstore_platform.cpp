#include "secretstore.h"

#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QUuid>
#include <QtGlobal>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif

namespace panbooru::backend
{

namespace
{

constexpr const char *kServiceName = "Panbooru";

#ifdef Q_OS_MACOS

/// Generic-password items in the login keychain, service "Panbooru", account = key.
class KeychainSecretStore : public SecretStore
{
public:
    bool set(const QString &key, const QString &value) override
    {
        const QByteArray data = value.toUtf8();
        CFDictionaryRef query = baseQuery(key);
        CFDataRef cfData = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(data.constData()),
                                        data.size());
        const void *k[] = {kSecValueData};
        const void *v[] = {cfData};
        CFDictionaryRef update = CFDictionaryCreate(nullptr, k, v, 1, &kCFTypeDictionaryKeyCallBacks,
                                                    &kCFTypeDictionaryValueCallBacks);
        OSStatus status = SecItemUpdate(query, update);
        if (status == errSecItemNotFound) {
            CFMutableDictionaryRef add = CFDictionaryCreateMutableCopy(nullptr, 0, query);
            CFDictionarySetValue(add, kSecValueData, cfData);
            status = SecItemAdd(add, nullptr);
            CFRelease(add);
        }
        CFRelease(update);
        CFRelease(cfData);
        CFRelease(query);
        return status == errSecSuccess;
    }

    QString get(const QString &key) const override
    {
        CFDictionaryRef base = baseQuery(key);
        CFMutableDictionaryRef query = CFDictionaryCreateMutableCopy(nullptr, 0, base);
        CFRelease(base);
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
        CFTypeRef result = nullptr;
        const OSStatus status = SecItemCopyMatching(query, &result);
        CFRelease(query);
        QString out;
        if (status == errSecSuccess && result) {
            const CFDataRef data = static_cast<CFDataRef>(result);
            out = QString::fromUtf8(reinterpret_cast<const char *>(CFDataGetBytePtr(data)),
                                    qsizetype(CFDataGetLength(data)));
        }
        if (result)
            CFRelease(result);
        return out;
    }

    bool remove(const QString &key) override
    {
        CFDictionaryRef query = baseQuery(key);
        const OSStatus status = SecItemDelete(query);
        CFRelease(query);
        return status == errSecSuccess || status == errSecItemNotFound;
    }

private:
    /// Caller owns the returned dictionary (a leaked temporary here would be a bug).
    static CFDictionaryRef baseQuery(const QString &key)
    {
        CFStringRef service = CFStringCreateWithCString(nullptr, kServiceName, kCFStringEncodingUTF8);
        const QByteArray account = key.toUtf8();
        CFStringRef acct = CFStringCreateWithBytes(
            nullptr, reinterpret_cast<const UInt8 *>(account.constData()), account.size(),
            kCFStringEncodingUTF8, false);
        const void *k[] = {kSecClass, kSecAttrService, kSecAttrAccount};
        const void *v[] = {kSecClassGenericPassword, service, acct};
        CFDictionaryRef d = CFDictionaryCreate(nullptr, k, v, 3, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
        CFRelease(service);
        CFRelease(acct);
        return d;
    }
};

#else

/// libsecret through the `secret-tool` CLI (attributes: service=panbooru, account=<key>).
class SecretToolStore : public SecretStore
{
public:
    explicit SecretToolStore(QString exe) : m_exe(std::move(exe)) {}

    bool set(const QString &key, const QString &value) override
    {
        QProcess p;
        p.start(m_exe, {"store", "--label=Panbooru", "service", "panbooru", "account", key});
        if (!p.waitForStarted(3000))
            return false;
        p.write(value.toUtf8());
        p.closeWriteChannel();
        return p.waitForFinished(5000) && p.exitStatus() == QProcess::NormalExit &&
               p.exitCode() == 0;
    }
    QString get(const QString &key) const override
    {
        QProcess p;
        p.start(m_exe, {"lookup", "service", "panbooru", "account", key});
        if (!p.waitForFinished(5000) || p.exitCode() != 0)
            return {};
        return QString::fromUtf8(p.readAllStandardOutput());
    }
    bool remove(const QString &key) override
    {
        QProcess p;
        p.start(m_exe, {"clear", "service", "panbooru", "account", key});
        return p.waitForFinished(5000) && p.exitStatus() == QProcess::NormalExit;
    }

private:
    QString m_exe;
};

#endif

/// Prefers `primary`; mirrors nothing into the file unless the primary fails.
class FallbackSecretStore : public SecretStore
{
public:
    FallbackSecretStore(std::unique_ptr<SecretStore> primary, std::unique_ptr<SecretStore> file)
        : m_primary(std::move(primary)), m_file(std::move(file))
    {
    }
    bool set(const QString &key, const QString &value) override
    {
        if (m_primary->set(key, value)) {
            m_file->remove(key); // never keep a stale plaintext copy
            return true;
        }
        return m_file->set(key, value);
    }
    QString get(const QString &key) const override
    {
        const QString v = m_primary->get(key);
        return v.isEmpty() ? m_file->get(key) : v;
    }
    bool remove(const QString &key) override
    {
        const bool a = m_primary->remove(key);
        const bool b = m_file->remove(key);
        return a || b;
    }

private:
    std::unique_ptr<SecretStore> m_primary;
    std::unique_ptr<SecretStore> m_file;
};

bool probe(SecretStore &store)
{
    const QString key = QStringLiteral("probe.") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool ok = store.set(key, QStringLiteral("ok")) && store.get(key) == QLatin1String("ok");
    store.remove(key);
    return ok;
}

} // namespace

std::unique_ptr<SecretStore> makePlatformSecretStore()
{
    std::unique_ptr<SecretStore> primary;
#ifdef Q_OS_MACOS
    primary = std::make_unique<KeychainSecretStore>();
#else
    const QString exe = QStandardPaths::findExecutable(QStringLiteral("secret-tool"));
    if (!exe.isEmpty())
        primary = std::make_unique<SecretToolStore>(exe);
#endif
    if (!primary || !probe(*primary))
        return nullptr;
    return primary;
}

std::unique_ptr<SecretStore> makeDefaultSecretStore(const QString &dataRoot)
{
    auto file = [&] { return std::make_unique<FileSecretStore>(dataRoot + "/secrets.json"); };
    const QByteArray forced = qgetenv("PANBOORU_SECRET_BACKEND").toLower();
    const QString root = QDir::cleanPath(dataRoot);
    const bool underTemp = root.startsWith(QDir::cleanPath(QDir::tempPath()) + QLatin1Char('/'));
    if (forced == "file" || underTemp)
        return file();
    std::unique_ptr<SecretStore> primary = makePlatformSecretStore();
    if (!primary)
        return file();
    return std::make_unique<FallbackSecretStore>(std::move(primary), file());
}

} // namespace panbooru::backend
