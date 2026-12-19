#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QString>
#include <functional>
#include <utility>

namespace panbooru::backend
{

/// Lookups of several steps (stored row, requests, storing the answer) that callers asking for the
/// same booru and name share from the first step to the last. Each has a guard object, the context
/// of its steps: it goes away when every caller is gone, so the rest is neither asked nor stored.
template <class... Answer> class JoinedLookups
{
public:
    using Key = QPair<QString, QString>; ///< booru, name
    using Done = std::function<void(Answer...)>;

    /// `owner`: parent of the guards, must outlive this.
    explicit JoinedLookups(QObject *owner) : m_owner(owner) {}
    ~JoinedLookups()
    {
        for (const Lookup &lookup : std::as_const(m_lookups)) {
            release(lookup);
            delete lookup.guard;
        }
    }
    JoinedLookups(const JoinedLookups &) = delete;
    JoinedLookups &operator=(const JoinedLookups &) = delete;

    /// Adds a caller. Returns the guard of a new lookup, which the caller must start; null when
    /// one is already running. `done` is not called once `context` is gone.
    QObject *join(const Key &key, QObject *context, Done done)
    {
        const bool running = m_lookups.contains(key);
        Lookup &lookup = m_lookups[key];
        if (!running)
            lookup.guard = new QObject(m_owner);
        QObject *guard = lookup.guard;
        lookup.waiters.append({context, std::move(done)});
        lookup.connections.append(QObject::connect(
            context, &QObject::destroyed, guard, [this, key, guard] { callerGone(key, guard); }));
        return running ? nullptr : guard;
    }

    /// Ends the lookup of `guard` and answers its callers. Does nothing when it has ended.
    void finish(const Key &key, QObject *guard, Answer... answer)
    {
        const auto it = m_lookups.find(key);
        if (it == m_lookups.end() || it->guard != guard)
            return;
        const Lookup lookup = *it;
        m_lookups.erase(it);
        release(lookup);
        guard->deleteLater();
        for (const Waiter &w : lookup.waiters)
            if (w.context)
                w.done(answer...);
    }

private:
    struct Waiter {
        QPointer<QObject> context;
        Done done;
    };
    struct Lookup {
        QObject *guard = nullptr;
        QList<Waiter> waiters;
        QList<QMetaObject::Connection> connections;
    };

    static void release(const Lookup &lookup)
    {
        for (const QMetaObject::Connection &c : lookup.connections)
            QObject::disconnect(c);
    }
    void callerGone(const Key &key, QObject *guard)
    {
        const auto it = m_lookups.find(key);
        if (it == m_lookups.end() || it->guard != guard)
            return;
        for (const Waiter &w : std::as_const(it->waiters))
            if (w.context)
                return;
        const Lookup lookup = *it;
        m_lookups.erase(it);
        release(lookup);
        guard->deleteLater();
    }

    QObject *m_owner;
    QHash<Key, Lookup> m_lookups;
};

} // namespace panbooru::backend
