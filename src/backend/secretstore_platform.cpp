#include "secretstore.h"

#include "backend/log.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QProcess>
#include <QPromise>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QtGlobal>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#elif defined(Q_OS_ANDROID)
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

#include <QHash>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

namespace panbooru::backend
{

namespace
{

/// Writes, reads and deletes a value: true when the store works.
bool probe(SecretStore &store)
{
    const QString key = QStringLiteral("probe.") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool ok = store.set(key, QStringLiteral("ok")) && store.get(key) == QLatin1String("ok");
    store.remove(key);
    return ok;
}

#ifdef Q_OS_MACOS

constexpr const char *kServiceName = "Panbooru";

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
        m_refused = status == errSecInteractionNotAllowed || status == errSecAuthFailed ||
                    status == errSecUserCanceled;
        return status == errSecSuccess;
    }

    /// The last `set` failed because the keychain is locked or the user said no, not because
    /// there is no keychain.
    bool refused() const { return m_refused; }

    QString get(const QString &key) const override
    {
        return read(key).value_or(QString());
    }

    std::optional<QString> read(const QString &key) const override
    {
        CFDictionaryRef base = baseQuery(key);
        CFMutableDictionaryRef query = CFDictionaryCreateMutableCopy(nullptr, 0, base);
        CFRelease(base);
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitOne);
        CFTypeRef result = nullptr;
        const OSStatus status = SecItemCopyMatching(query, &result);
        CFRelease(query);
        if (status != errSecSuccess && status != errSecItemNotFound) {
            // Denied or cancelled (Escape) at the access prompt, locked, or no UI allowed.
            if (result)
                CFRelease(result);
            return std::nullopt;
        }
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

    std::atomic<bool> m_refused = false;
};

#elif defined(Q_OS_ANDROID)

/// Android Keystore through org.panbooru.app.SecretVault (src/app/android): AES-GCM with a
/// Keystore-held key, ciphertext in the app's private SharedPreferences.
class AndroidKeystoreSecretStore : public SecretStore
{
public:
    bool set(const QString &key, const QString &value) override
    {
        const jboolean ok = QJniObject::callStaticMethod<jboolean>(
            kClass, "set", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Z",
            context().object(), QJniObject::fromString(key).object<jstring>(),
            QJniObject::fromString(value).object<jstring>());
        return !clearException() && ok;
    }

    QString get(const QString &key) const override { return read(key).value_or(QString()); }

    std::optional<QString> read(const QString &key) const override
    {
        const QJniObject value = QJniObject::callStaticObjectMethod(
            kClass, "get", "(Landroid/content/Context;Ljava/lang/String;)Ljava/lang/String;",
            context().object(), QJniObject::fromString(key).object<jstring>());
        if (clearException() || !value.isValid())
            return std::nullopt; // the vault answers null when the value could not be read
        return value.toString();
    }

    bool remove(const QString &key) override
    {
        const jboolean ok = QJniObject::callStaticMethod<jboolean>(
            kClass, "remove", "(Landroid/content/Context;Ljava/lang/String;)Z", context().object(),
            QJniObject::fromString(key).object<jstring>());
        return !clearException() && ok;
    }

private:
    static constexpr const char *kClass = "org/panbooru/app/SecretVault";

    static QJniObject context() { return QNativeInterface::QAndroidApplication::context(); }

    /// True when the call threw (e.g. the class is missing); the exception is cleared.
    static bool clearException()
    {
        QJniEnvironment env;
        return env.checkAndClearExceptions(QJniEnvironment::OutputMode::Silent);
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
        if (!succeeded(p))
            return false;
        m_opened = true;
        return true;
    }
    QString get(const QString &key) const override
    {
        return read(key).value_or(QString());
    }
    std::optional<QString> read(const QString &key) const override
    {
        QProcess p;
        p.start(m_exe, {"lookup", "service", "panbooru", "account", key});
        if (!p.waitForFinished(5000) || p.exitStatus() != QProcess::NormalExit)
            return std::nullopt;
        if (p.exitCode() != 0) {
            // Not found, or a keyring that stays locked: `lookup` says the same for both, so it
            // counts as not found only once a value could be stored.
            return m_opened ? std::optional<QString>(QString()) : std::nullopt;
        }
        return QString::fromUtf8(p.readAllStandardOutput());
    }
    bool remove(const QString &key) override
    {
        QProcess p;
        p.start(m_exe, {"clear", "service", "panbooru", "account", key});
        return succeeded(p);
    }
    void retryUnreadable() override
    {
        if (!m_opened)
            probe(*this);
    }

private:
    static bool succeeded(QProcess &p)
    {
        return p.waitForFinished(5000) && p.exitStatus() == QProcess::NormalExit &&
               p.exitCode() == 0;
    }

    QString m_exe;
    std::atomic<bool> m_opened = false; ///< A value was stored, so the keyring is not locked.
};

#endif

/// The names (never the values) of the keys the OS keychain holds, one per line in
/// `<dataRoot>/keychain-keys`. With a keychain that does not open, they tell a key that can't be
/// read from one never stored. Used from the loader and writer threads.
class HeldKeys
{
public:
    explicit HeldKeys(QString path) : m_path(std::move(path)) {}
    bool isEmpty() const { return names().isEmpty(); }
    bool contains(const QString &key) const { return names().contains(key.toUtf8()); }
    /// The keychain took or deleted `key`.
    void changed(const QString &key, bool held)
    {
        QMutexLocker lock(&m_mutex);
        ++m_changes;
        note(key, held);
    }
    int changes() const { return m_changes; }
    /// `key` was read, starting at `changes() == since`. A change made meanwhile knows better.
    void seen(const QString &key, bool held, int since)
    {
        QMutexLocker lock(&m_mutex);
        if (m_changes == since)
            note(key, held);
    }

private:
    void note(const QString &key, bool held)
    {
        QList<QByteArray> all = names();
        const QByteArray name = key.toUtf8();
        if (all.contains(name) == held)
            return;
        if (held)
            all.append(name);
        else
            all.removeAll(name);
        QDir().mkpath(QFileInfo(m_path).path());
        QSaveFile f(m_path);
        if (!f.open(QIODevice::WriteOnly) || f.write(all.join('\n')) < 0 || !f.commit())
            qCWarning(lcApi) << "secret store: could not note what the OS keychain holds";
    }
    QList<QByteArray> names() const
    {
        QFile f(m_path);
        const QByteArray all = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        return all.isEmpty() ? QList<QByteArray>() : all.split('\n');
    }

    QString m_path;
    QMutex m_mutex;
    std::atomic<int> m_changes = 0;
};

/// Stores in `primary`, and in the file only what the primary refuses. A value in the file is
/// thus newer than the primary's and is the one read, until the primary takes a value again.
/// `held` keeps track of the keys in the primary. With `onlyHeld` (a primary that did not open and
/// did not say why) the keys not in there count as not set instead of unreadable.
class FallbackSecretStore : public SecretStore
{
public:
    FallbackSecretStore(std::unique_ptr<SecretStore> primary, std::unique_ptr<SecretStore> file,
                        std::unique_ptr<HeldKeys> held, bool onlyHeld = false)
        : m_primary(std::move(primary)), m_file(std::move(file)), m_held(std::move(held)),
          m_onlyHeld(onlyHeld)
    {
    }
    bool set(const QString &key, const QString &value) override
    {
        if (m_primary->set(key, value)) {
            m_held->changed(key, !value.isEmpty());
            m_file->remove(key); // never keep a stale plaintext copy: it would be read
            return m_file->get(key).isEmpty();
        }
        return m_file->set(key, value);
    }
    QString get(const QString &key) const override { return read(key).value_or(QString()); }
    std::optional<QString> read(const QString &key) const override
    {
        const QString file = m_file->get(key);
        if (!file.isEmpty())
            return file;
        const int since = m_held->changes();
        std::optional<QString> value = m_primary->read(key);
        // Gone although it was there: deleted outside the app, or `secret-tool` says so of a keyring
        // that was locked meanwhile. Only one that still takes a value tells.
        if (value && value->isEmpty() && m_held->contains(key))
            value = probe(*m_primary) ? m_primary->read(key) : std::nullopt;
        if (value)
            m_held->seen(key, !value->isEmpty(), since);
        else if (neverStored(key))
            return QString();
        return value; // nothing when the keychain could not be read
    }
    bool remove(const QString &key) override
    {
        const bool removed = m_primary->remove(key);
        if (removed)
            m_held->changed(key, false);
        m_file->remove(key);
        return (removed || neverStored(key)) && m_file->get(key).isEmpty();
    }
    void retryUnreadable() override { m_primary->retryUnreadable(); }

private:
    bool neverStored(const QString &key) const { return m_onlyHeld && !m_held->contains(key); }

    std::unique_ptr<SecretStore> m_primary;
    std::unique_ptr<SecretStore> m_file;
    std::unique_ptr<HeldKeys> m_held;
    const bool m_onlyHeld;
};

struct Keychain {
    std::unique_ptr<SecretStore> store; ///< Null when this system has none.
    bool works = false;                 ///< Its probe succeeded.
    bool refused = false;               ///< Surely there, but locked or denied (macOS tells).
};

Keychain findKeychain()
{
    Keychain k;
#ifdef Q_OS_MACOS
    auto keychain = std::make_unique<KeychainSecretStore>();
    k.works = probe(*keychain);
    k.refused = !k.works && keychain->refused();
    k.store = std::move(keychain);
#else
#ifdef Q_OS_ANDROID
    k.store = std::make_unique<AndroidKeystoreSecretStore>();
#else
    const QString exe = QStandardPaths::findExecutable(QStringLiteral("secret-tool"));
    if (!exe.isEmpty())
        k.store = std::make_unique<SecretToolStore>(exe);
#endif
    k.works = k.store && probe(*k.store);
#endif
    return k;
}

} // namespace

std::unique_ptr<SecretStore> makePlatformSecretStore()
{
    Keychain keychain = findKeychain();
    return keychain.works ? std::move(keychain.store) : nullptr;
}

namespace
{
/// Keeps the credentials in memory so reads on the GUI thread never touch the OS keychain: a
/// keychain read can block on an access prompt (every rebuilt binary triggers one on macOS) and
/// would freeze the UI. The known keys are loaded once on a worker thread; `get` waits for that
/// at most `kWaitMs`, then answers from the cache (empty if the load is still pending). Writes
/// go to the keychain on a writer thread, in order, for the same reason.
class CachedSecretStore : public SecretStore
{
    struct Write {
        Change change;
        std::shared_ptr<QPromise<bool>> result;
    };

    // Shared with the loader and writer threads, which may outlive the store when the keychain is
    // blocked on an access prompt at quit: they are detached and only touch this state.
    struct State {
        std::function<std::unique_ptr<SecretStore>()> factory; ///< Builds `inner` on the loader.
        std::shared_ptr<SecretStore> inner;
        bool built = false;
        bool building = false; ///< A loader is running `factory`.
        QStringList preload;
        QMutex mutex;
        QWaitCondition done;
        QHash<QString, QString> cache;
        QSet<QString> touched;
        QSet<QString> failed; ///< Read failed (denied/cancelled prompt): value unknown, not "".
        bool ready = false;
        bool reloading = false;
        QHash<QString, int> loading; ///< Keys with a read under way (count of loaders).
        struct Waiter {
            QStringList keys;
            std::shared_ptr<QPromise<void>> loaded;
        };
        QList<Waiter> waiters; ///< `whenLoaded` calls waiting for `loading` keys.
        QList<Write> writes; ///< Queued for the writer thread.
        bool writing = false; ///< The writer thread is running.
    };

    /// What a change sees on the writer thread: the keychain. Every value that reached it goes
    /// into the cache with `commit`, once the change is over, so a reader never sees half of it
    /// (a new user id with the old key).
    class WriteThrough : public SecretStore
    {
    public:
        WriteThrough(State &st, SecretStore &inner) : m_st(st), m_inner(inner) {}
        bool set(const QString &key, const QString &value) override
        {
            // Only a value that reached the keychain replaces the cached one: a failed write must
            // not leave the source using credentials that were never stored.
            if (!m_inner.set(key, value))
                return false;
            m_changed.insert(key, value);
            return true;
        }
        QString get(const QString &key) const override { return read(key).value_or(QString()); }
        std::optional<QString> read(const QString &key) const override
        {
            if (const auto it = m_changed.constFind(key); it != m_changed.cend())
                return *it;
            {
                QMutexLocker lock(&m_st.mutex);
                if (m_st.cache.contains(key) && !m_st.failed.contains(key))
                    return m_st.cache.value(key);
            }
            return m_inner.read(key);
        }
        bool remove(const QString &key) override
        {
            m_changed.insert(key, QString()); // no longer used, even if it can't be deleted
            return m_inner.remove(key);
        }
        void commit()
        {
            QMutexLocker lock(&m_st.mutex);
            for (auto it = m_changed.cbegin(); it != m_changed.cend(); ++it) {
                m_st.cache.insert(it.key(), it.value());
                m_st.touched.insert(it.key());
                m_st.failed.remove(it.key());
            }
        }

    private:
        State &m_st;
        SecretStore &m_inner;
        QHash<QString, QString> m_changed;
    };

    static bool anyLoading(const State &st, const QStringList &keys)
    {
        for (const QString &key : keys)
            if (st.loading.contains(key))
                return true;
        return false;
    }

    /// The first load (marks the cache ready), a retry of failed reads, or keys added later.
    enum class Load { Initial, Retry, Added };

    /// Reads `keys` on a new thread.
    static void load(std::shared_ptr<State> st, QStringList keys, Load kind)
    {
        {
            QMutexLocker lock(&st->mutex);
            for (const QString &key : keys)
                ++st->loading[key];
        }
        std::thread([st = std::move(st), keys = std::move(keys), kind] {
            std::shared_ptr<SecretStore> inner;
            bool build = false;
            {
                // Another loader (a later preload) may already be choosing the store: wait for it
                // rather than probing the keychain twice.
                QMutexLocker lock(&st->mutex);
                while (!st->built && st->building)
                    st->done.wait(&st->mutex);
                inner = st->inner;
                build = !st->built;
                if (build)
                    st->building = true;
            }
            if (build) {
                // Choosing the store probes the keychain (a write, read and delete that may show
                // an access prompt or wait on secret-tool), so it happens here, not at startup.
                inner = std::shared_ptr<SecretStore>(st->factory());
                QMutexLocker lock(&st->mutex);
                st->inner = inner;
                st->built = true;
                st->building = false;
                st->done.wakeAll();
            }
            QList<std::shared_ptr<QPromise<void>>> finished;
            QHash<QString, std::optional<QString>> loaded;
            if (inner && kind == Load::Retry)
                inner->retryUnreadable();
            for (const QString &key : keys)
                loaded.insert(key, inner ? inner->read(key) : std::nullopt);
            {
                QMutexLocker lock(&st->mutex);
                for (auto it = loaded.begin(); it != loaded.end(); ++it) {
                    if (st->touched.contains(it.key())) // a set/remove during the load wins
                        continue;
                    if (it.value()) {
                        st->cache.insert(it.key(), *it.value());
                        st->failed.remove(it.key());
                    } else {
                        st->failed.insert(it.key());
                    }
                }
                if (kind == Load::Initial)
                    st->ready = true;
                if (kind == Load::Retry)
                    st->reloading = false;
                for (const QString &key : keys)
                    if (--st->loading[key] <= 0)
                        st->loading.remove(key);
                for (auto it = st->waiters.begin(); it != st->waiters.end();) {
                    if (anyLoading(*st, it->keys)) {
                        ++it;
                        continue;
                    }
                    finished.append(it->loaded);
                    it = st->waiters.erase(it);
                }
            }
            st->done.wakeAll();
            for (const auto &promise : finished)
                promise->finish();
        }).detach();
    }

    /// Runs the queued writes until none are left. Started with `writing` set.
    static void write(std::shared_ptr<State> st)
    {
        std::thread([st = std::move(st)] {
            std::shared_ptr<SecretStore> inner;
            {
                // Null if the keychain probe has not finished in time: the writes then fail
                // (SECRET_UNAVAILABLE) instead of waiting on the prompt for ever.
                QMutexLocker lock(&st->mutex);
                QDeadlineTimer deadline(kBuildWaitMs);
                while (!st->built && !st->inner)
                    if (!st->done.wait(&st->mutex, deadline))
                        break;
                inner = st->inner;
            }
            for (;;) {
                Write w;
                {
                    QMutexLocker lock(&st->mutex);
                    if (st->writes.isEmpty()) {
                        st->writing = false;
                        st->done.wakeAll();
                        return;
                    }
                    w = st->writes.takeFirst();
                }
                bool ok = false;
                if (inner) {
                    WriteThrough view(*st, *inner);
                    ok = w.change(view);
                    view.commit();
                }
                w.result->addResult(ok);
                w.result->finish();
            }
        }).detach();
    }

public:
    explicit CachedSecretStore(std::function<std::unique_ptr<SecretStore>()> factory,
                               QStringList preload)
        : m_s(std::make_shared<State>())
    {
        m_s->factory = std::move(factory);
        m_s->preload = std::move(preload);
        load(m_s, m_s->preload, Load::Initial);
    }
    ~CachedSecretStore() override
    {
        // A quit right after saving should not lose the write (bounded: a prompt may be open).
        QMutexLocker lock(&m_s->mutex);
        QDeadlineTimer deadline(kBuildWaitMs);
        while (m_s->writing)
            if (!m_s->done.wait(&m_s->mutex, deadline))
                break;
    }
    void apply(Change change, QObject *context, std::function<void(bool ok)> done) override
    {
        auto result = std::make_shared<QPromise<bool>>();
        result->start();
        if (done && context)
            result->future().then(context, [done = std::move(done)](bool ok) { done(ok); });
        QMutexLocker lock(&m_s->mutex);
        m_s->writes.append(Write{std::move(change), std::move(result)});
        if (m_s->writing)
            return;
        m_s->writing = true;
        write(m_s);
    }
    bool set(const QString &key, const QString &value) override
    {
        apply([key, value](SecretStore &s) { return s.set(key, value); }, nullptr, {});
        return true;
    }
    QString get(const QString &key) const override
    {
        QMutexLocker lock(&m_s->mutex);
        QDeadlineTimer deadline(kWaitMs);
        while (!m_s->ready && !m_s->cache.contains(key))
            if (!m_s->done.wait(&m_s->mutex, deadline))
                break;
        if (m_s->cache.contains(key))
            return m_s->cache.value(key);
        if (m_s->preload.contains(key))
            return {}; // known key, not loaded in time: never block the caller on the keychain
        lock.unlock();
        const std::shared_ptr<SecretStore> inner = innerStore();
        return inner ? inner->get(key) : QString();
    }
    bool remove(const QString &key) override
    {
        apply([key](SecretStore &s) { return s.remove(key); }, nullptr, {});
        return true;
    }
    bool readable(const QString &key) const override
    {
        QMutexLocker lock(&m_s->mutex);
        if (!m_s->preload.contains(key))
            return true;
        return m_s->cache.contains(key) && !m_s->failed.contains(key);
    }
    void retryUnreadable() override
    {
        QStringList keys;
        {
            QMutexLocker lock(&m_s->mutex);
            if (!m_s->ready || m_s->reloading || m_s->failed.isEmpty())
                return;
            keys = QStringList(m_s->failed.begin(), m_s->failed.end());
            m_s->reloading = true;
        }
        load(m_s, keys, Load::Retry);
    }
    bool pending(const QString &key) const override
    {
        QMutexLocker lock(&m_s->mutex);
        return m_s->loading.contains(key);
    }
    void whenLoaded(const QStringList &keys, QObject *context, std::function<void()> done) override
    {
        if (!context || !done)
            return;
        auto loaded = std::make_shared<QPromise<void>>();
        loaded->start();
        // A continuation with a context runs on the context's thread and is dropped with it.
        loaded->future().then(context, [done = std::move(done)] { done(); });
        {
            QMutexLocker lock(&m_s->mutex);
            if (anyLoading(*m_s, keys)) {
                m_s->waiters.append({keys, loaded});
                return;
            }
        }
        loaded->finish();
    }
    void preload(const QStringList &keys) override
    {
        QStringList added;
        {
            QMutexLocker lock(&m_s->mutex);
            for (const QString &key : keys) {
                if (m_s->preload.contains(key) || added.contains(key))
                    continue;
                added << key;
                m_s->preload << key;
            }
        }
        if (!added.isEmpty())
            load(m_s, added, Load::Added);
    }

private:
    /// The store behind the cache, waiting (bounded) while the loader still chooses it. Null if
    /// the keychain probe has not finished in time.
    std::shared_ptr<SecretStore> innerStore() const
    {
        QMutexLocker lock(&m_s->mutex);
        QDeadlineTimer deadline(kBuildWaitMs);
        while (!m_s->built && !m_s->inner)
            if (!m_s->done.wait(&m_s->mutex, deadline))
                break;
        return m_s->inner;
    }

    static constexpr unsigned long kWaitMs = 150;
    static constexpr int kBuildWaitMs = 10'000;
    std::shared_ptr<State> m_s;
};
} // namespace

std::unique_ptr<SecretStore> makeCachedSecretStore(std::unique_ptr<SecretStore> inner,
                                                   QStringList preload)
{
    auto held = std::make_shared<std::unique_ptr<SecretStore>>(std::move(inner));
    return std::make_unique<CachedSecretStore>([held] { return std::move(*held); },
                                               std::move(preload));
}

std::unique_ptr<SecretStore> makeCachedSecretStore(std::function<std::unique_ptr<SecretStore>()> build,
                                                   QStringList preload)
{
    return std::make_unique<CachedSecretStore>(std::move(build), std::move(preload));
}

std::unique_ptr<SecretStore> makeDefaultSecretStore(const QString &dataRoot)

{
    auto file = [&] { return std::make_unique<FileSecretStore>(dataRoot + "/secrets.json"); };
    const QByteArray forced = qgetenv("PANBOORU_SECRET_BACKEND").toLower();
    const QString root = QDir::cleanPath(dataRoot);
    const bool underTemp = root.startsWith(QDir::cleanPath(QDir::tempPath()) + QLatin1Char('/'));
    if (forced == "file" || underTemp)
        return file();
    // The keychain probe runs on the cache's loader thread (it can block on a prompt).
    return std::make_unique<CachedSecretStore>(
        [dataRoot]() -> std::unique_ptr<SecretStore> {
            Keychain keychain = findKeychain();
            auto fallbackFile = std::make_unique<FileSecretStore>(dataRoot + "/secrets.json");
            auto held = std::make_unique<HeldKeys>(dataRoot + "/keychain-keys");
            // One that fails its probe is used all the same when it said that it is locked, or
            // when it holds a key: that key is then unreadable, not "not set".
            const bool there = keychain.works || keychain.refused;
            if (!keychain.store || (!there && held->isEmpty())) {
                qCInfo(lcApi) << "secret store: no OS keychain, using the data directory file";
                return fallbackFile;
            }
            qCInfo(lcApi) << (keychain.works ? "secret store: OS keychain"
                                             : "secret store: the OS keychain is locked");
            return std::make_unique<FallbackSecretStore>(
                std::move(keychain.store), std::move(fallbackFile), std::move(held), !there);
        },
        QStringList{QStringLiteral("gelbooru.userId"), QStringLiteral("gelbooru.apiKey"),
                    QStringLiteral("gelbooru.validated")});
}

} // namespace panbooru::backend
