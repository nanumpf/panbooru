#include "booruregistry.h"

#include "backend/log.h"
#include "backend/net/destinationpolicy.h"
#include "backend/source/gelbooruclient.h"
#include "core/postkey.h"

#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <algorithm>
#include <memory>

namespace panbooru::backend
{

namespace
{

using Entry = BooruRegistry::Entry;

bool hostsOverlap(const QString &a, const QString &b)
{
    return a == b || a.endsWith(QLatin1Char('.') + b) || b.endsWith(QLatin1Char('.') + a);
}

/// True when a site or API host of `profile` equals, contains or is contained in one of an
/// entry's hosts at a label boundary.
bool overlapsHosts(const core::BooruProfile &profile, const QStringList &hosts)
{
    for (const QString &mine : {profile.siteHost, profile.apiHost})
        for (const QString &theirs : hosts)
            if (hostsOverlap(mine, theirs))
                return true;
    return false;
}

bool overlapsAny(const core::BooruProfile &profile, const QList<Entry> &entries)
{
    for (const Entry &e : entries)
        if (overlapsHosts(profile, {e.profile.siteHost, e.profile.apiHost}))
            return true;
    return false;
}

/// The profile as `add` would store it, when it survives the JSON round trip unchanged.
bool roundTrips(const core::BooruProfile &profile)
{
    const auto back = core::profileFromJson(profile.id, core::profileToJson(profile));
    return back && *back == profile;
}

Entry gelbooruEntry()
{
    return {core::gelbooruProfile(), true, true, {}};
}

/// Exactly one default: the stored one when it is the only one marked and enabled, else
/// Gelbooru when enabled, else the first enabled one, else Gelbooru. True when it moved.
bool settleDefault(QList<Entry> &entries)
{
    int marked = 0;
    for (const Entry &e : entries)
        marked += e.isDefault;
    if (marked == 1)
        for (const Entry &e : entries)
            if (e.isDefault && e.enabled)
                return false;
    qsizetype pick = -1;
    for (qsizetype i = 0; i < entries.size() && pick < 0; ++i)
        if (entries[i].enabled)
            pick = i;
    for (qsizetype i = 0; i < entries.size(); ++i)
        if (entries[i].profile.id == core::kGelbooru && (entries[i].enabled || pick < 0))
            pick = i;
    for (qsizetype i = 0; i < entries.size(); ++i)
        entries[i].isDefault = i == pick;
    return true;
}

struct Loaded {
    QList<Entry> entries;
    QList<std::pair<QString, QStringList>> hidden; ///< id and hosts of each skipped row
};

/// DB thread. Reads every row, Gelbooru first then by position; puts back a missing Gelbooru
/// row and stores a settled default.
Loaded loadEntries(QSqlDatabase &db)
{
    QSqlQuery insert(db);
    if (!insert.exec(QStringLiteral(
            "insert or ignore into boorus (id, profile, enabled, is_default, position) values "
            "('gelbooru', '{}', 1, 0, (select coalesce(min(position), 1) - 1 from boorus))")))
        qCWarning(lcApi) << "Could not put back Gelbooru's booru row:" << insert.lastError().text();

    QList<Entry> entries;
    QList<std::pair<QString, QStringList>> hidden;
    QStringList overlapping;
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("select id, profile, enabled, is_default, icon from boorus "
                               "order by id = 'gelbooru' desc, position, id")))
        qCWarning(lcApi) << "Could not read the stored boorus:" << q.lastError().text();
    while (q.next()) {
        const QString id = q.value(0).toString();
        Entry e;
        e.enabled = q.value(2).toInt() != 0;
        e.isDefault = q.value(3).toInt() != 0;
        if (id == core::kGelbooru) {
            e.profile = core::gelbooruProfile();
        } else {
            const QJsonDocument doc = QJsonDocument::fromJson(q.value(1).toByteArray());
            const auto profile =
                doc.isObject() ? core::profileFromJson(id, doc.object()) : std::nullopt;
            if (!profile) {
                qCWarning(lcApi) << "Skipped a stored booru that could not be read";
                hidden.append({id, {id}}); // the id of a booru other than Gelbooru is its host
                continue;
            }
            if (overlapsAny(*profile, entries)) {
                // Switched off, so it doesn't come back on once the other booru is removed.
                qCWarning(lcApi) << "Skipped a stored booru whose hosts overlap another booru";
                if (e.enabled)
                    overlapping << id;
                hidden.append({id, {profile->siteHost, profile->apiHost}});
                continue;
            }
            e.profile = *profile;
        }
        e.iconPng = q.value(4).toByteArray();
        e.iconTried = !q.isNull(4);
        entries.append(e);
    }
    if (entries.isEmpty() || entries.first().profile.id != core::kGelbooru)
        entries.prepend(gelbooruEntry()); // the insert failed: Gelbooru is always there

    for (const QString &id : std::as_const(overlapping)) {
        QSqlQuery off(db);
        off.prepare(QStringLiteral("update boorus set enabled = 0 where id = ?"));
        off.addBindValue(id);
        if (!off.exec())
            qCWarning(lcApi) << "Could not switch off an overlapping booru:"
                             << off.lastError().text();
    }

    if (settleDefault(entries)) {
        QString id;
        for (const Entry &e : entries)
            if (e.isDefault)
                id = e.profile.id;
        QSqlQuery update(db);
        update.prepare(QStringLiteral("update boorus set is_default = (id = ?)"));
        update.addBindValue(id);
        if (!update.exec())
            qCWarning(lcApi) << "Could not store the default booru:" << update.lastError().text();
    }
    return {entries, hidden};
}

/// Runs `work` on the DB thread, then `done(ok)` on `context`'s thread.
void runWrite(Backend &backend, QObject *context, std::function<bool(QSqlDatabase &)> work,
              std::function<void(bool)> done)
{
    auto ok = std::make_shared<bool>(false);
    backend.db().run([ok, work = std::move(work)](QSqlDatabase &db) { *ok = work(db); }, context,
                     [ok, done = std::move(done)] { done(*ok); });
}

bool exec(QSqlDatabase &db, const QString &sql, const QVariantList &values)
{
    QSqlQuery q(db);
    q.prepare(sql);
    for (const QVariant &v : values)
        q.addBindValue(v);
    return q.exec();
}

Result notFound()
{
    return Result::notFound(QStringLiteral("No such booru"));
}

Result conflict(const QString &message)
{
    return Result::error(QStringLiteral("CONFLICT"), message);
}

Result failed()
{
    return Result::internal(QStringLiteral("The boorus could not be saved"));
}

QJsonObject idJson(const QString &id)
{
    return {{QStringLiteral("id"), id}};
}

} // namespace

BooruRegistry::BooruRegistry(Backend &backend) : Service(backend), m_entries{gelbooruEntry()}
{
    // The load is the first operation; nothing runs before `start`.
    enqueue([this](std::function<void()> next) { load(std::move(next)); });
}

void BooruRegistry::start()
{
    m_started = true;
    runNext();
}

void BooruRegistry::enqueue(Op op)
{
    m_ops.push_back(std::move(op));
    runNext();
}

void BooruRegistry::runNext()
{
    if (!m_started || m_running || m_ops.empty())
        return;
    m_running = true;
    Op op = std::move(m_ops.front());
    m_ops.pop_front();
    op([this] {
        m_running = false;
        runNext();
    });
}

void BooruRegistry::load(std::function<void()> next)
{
    auto loaded = std::make_shared<Loaded>();
    backend().db().run([loaded](QSqlDatabase &db) { *loaded = loadEntries(db); }, this,
                       [this, loaded, next = std::move(next)] {
                           m_entries = loaded->entries;
                           m_hidden.clear();
                           for (const auto &[id, hosts] : std::as_const(loaded->hidden))
                               m_hidden.append({id, hosts});
                           m_loaded = true;
                           publish();
                           next();
                       });
}

void BooruRegistry::whenLoaded(std::function<void()> fn)
{
    if (m_loaded) {
        fn();
        return;
    }
    enqueue([fn = std::move(fn)](std::function<void()> next) {
        fn();
        next();
    });
}

QList<Entry> BooruRegistry::entries() const
{
    return m_entries;
}

const Entry *BooruRegistry::find(const QString &id) const
{
    for (const Entry &e : m_entries)
        if (e.profile.id == id)
            return &e;
    return nullptr;
}

Entry *BooruRegistry::find(const QString &id)
{
    return const_cast<Entry *>(std::as_const(*this).find(id));
}

std::optional<core::BooruProfile> BooruRegistry::profile(const QString &id) const
{
    if (const Entry *e = find(id))
        return e->profile;
    return std::nullopt;
}

bool BooruRegistry::usable(const QString &id, bool safe) const
{
    const Entry *e = find(id);
    if (!e || !e->enabled || (safe && !e->profile.hasGeneral))
        return false;
    // Gelbooru searches without a key today; that stays.
    if (id == core::kGelbooru || !e->profile.needsKey)
        return true;
    // A key still being read is not missing: requests wait for it (GelbooruClient). Only one
    // read and absent, or whose read failed, is.
    const BooruSecretKeys keys = secretKeys(id);
    SecretStore &secrets = backend().secrets();
    const auto there = [&secrets](const QString &key) {
        return secrets.pending(key) || (secrets.readable(key) && !secrets.get(key).isEmpty());
    };
    return there(keys.userId) && there(keys.apiKey);
}

QString BooruRegistry::defaultBooru(bool safe) const
{
    for (const Entry &e : m_entries)
        if (e.isDefault && usable(e.profile.id, safe))
            return e.profile.id;
    for (const Entry &e : m_entries)
        if (usable(e.profile.id, safe))
            return e.profile.id;
    return {};
}

QList<DestinationOptions> BooruRegistry::destinations() const
{
    QList<DestinationOptions> out;
    for (const Entry &e : m_entries) {
        DestinationOptions o = DestinationOptions::forProfile(e.profile);
        o.mediaOnly = !e.enabled;
        out.append(o);
    }
    if (m_probe)
        out.append(DestinationOptions::forProfile(*m_probe));
    return out;
}

void BooruRegistry::pushDestinations()
{
    // A probe never shares a host with a stored booru, not even one added after it.
    if (m_probe && hostsTaken(*m_probe)) {
        qCWarning(lcApi) << "Probe dropped: overlaps a stored booru";
        m_probe.reset();
    }
    if (SafeFetcher *fetcher = backend().fetcher())
        fetcher->setDestinations(destinations());
    else
        qCWarning(lcApi) << "No fetcher to give the booru destinations to";
}

void BooruRegistry::publish()
{
    pushDestinations();
    QStringList keys;
    for (const Entry &e : m_entries) {
        if (!e.enabled)
            continue;
        const BooruSecretKeys k = secretKeys(e.profile.id);
        keys << k.userId << k.apiKey << k.validated;
    }
    backend().secrets().preload(keys);
    watchPendingKeys();
    emit changed();
}

void BooruRegistry::watchPendingKeys()
{
    if (m_watchingKeys)
        return;
    SecretStore &secrets = backend().secrets();
    QStringList pending;
    for (const Entry &e : std::as_const(m_entries)) {
        if (!e.enabled)
            continue;
        const BooruSecretKeys k = secretKeys(e.profile.id);
        for (const QString &key : {k.userId, k.apiKey})
            if (secrets.pending(key))
                pending << key;
    }
    if (pending.isEmpty())
        return;
    // `usable` may change once the keys are read. Keys preloaded meanwhile are picked up by the
    // next wait.
    m_watchingKeys = true;
    secrets.whenLoaded(pending, this, [this] {
        m_watchingKeys = false;
        watchPendingKeys();
        emit changed();
    });
}

void BooruRegistry::credentialsChanged()
{
    watchPendingKeys();
    emit changed();
}

bool BooruRegistry::hostsTaken(const core::BooruProfile &profile) const
{
    if (overlapsAny(profile, m_entries))
        return true;
    for (const Hidden &h : m_hidden)
        if (overlapsHosts(profile, h.hosts))
            return true;
    return false;
}

bool BooruRegistry::setProbe(std::optional<core::BooruProfile> candidate)
{
    // Before the load only Gelbooru is known: nothing to check a candidate against.
    if (candidate && !m_loaded) {
        qCWarning(lcApi) << "Refused a booru candidate before the boorus were loaded";
        return false;
    }
    if (candidate &&
        (candidate->id == core::kGelbooru || !roundTrips(*candidate) || hostsTaken(*candidate))) {
        qCWarning(lcApi) << "Refused a booru candidate that could not be read or overlaps a booru";
        m_probe.reset();
        pushDestinations();
        return false;
    }
    m_probe = std::move(candidate);
    pushDestinations();
    return true;
}

void BooruRegistry::add(const core::BooruProfile &profile, const QByteArray &iconPng, Reply reply)
{
    enqueue([this, profile, iconPng, reply](std::function<void()> next) {
        if (refuseWrite(reply))
            return next();
        const bool hidden = std::any_of(m_hidden.cbegin(), m_hidden.cend(),
                                        [&](const Hidden &h) { return h.id == profile.id; });
        if (profile.id == core::kGelbooru || find(profile.id) || hidden) {
            reply(conflict(QStringLiteral("This booru is already added")));
            return next();
        }
        if (!roundTrips(profile)) {
            reply(Result::badRequest(QStringLiteral("This booru can't be added")));
            return next();
        }
        if (hostsTaken(profile)) {
            reply(conflict(QStringLiteral("This site belongs to a booru already added")));
            return next();
        }
        const QByteArray json =
            QJsonDocument(core::profileToJson(profile)).toJson(QJsonDocument::Compact);
        runWrite(
            backend(), this,
            [id = profile.id, json, iconPng](QSqlDatabase &db) {
                // No icon is stored as an empty blob, not NULL: the add tried it.
                return exec(db,
                            QStringLiteral("insert into boorus "
                                           "(id, profile, enabled, is_default, position, icon) "
                                           "values (?, ?, 1, 0, (select coalesce(max(position), 0) "
                                           "+ 1 from boorus), coalesce(?, zeroblob(0)))"),
                            {id, QString::fromUtf8(json),
                             iconPng.isEmpty() ? QVariant(QMetaType(QMetaType::QByteArray))
                                               : QVariant(iconPng)});
            },
            [this, profile, iconPng, reply, next](bool ok) {
                if (!ok) {
                    reply(failed());
                    return next();
                }
                m_entries.append({profile, true, false, iconPng, true});
                publish();
                reply(Result::success(idJson(profile.id)));
                next();
            });
    });
}

void BooruRegistry::setIcon(const QString &id, const QByteArray &iconPng, Reply reply)
{
    enqueue([this, id, iconPng, reply](std::function<void()> next) {
        if (refuseWrite(reply))
            return next();
        if (!find(id)) {
            reply(notFound());
            return next();
        }
        runWrite(
            backend(), this,
            [id, iconPng](QSqlDatabase &db) {
                // A failed fetch is an empty blob, not NULL, so it isn't tried again.
                return exec(db,
                            QStringLiteral(
                                "update boorus set icon = coalesce(?, zeroblob(0)) where id = ?"),
                            {iconPng.isEmpty() ? QVariant(QMetaType(QMetaType::QByteArray))
                                               : QVariant(iconPng),
                             id});
            },
            [this, id, iconPng, reply, next](bool ok) {
                if (!ok) {
                    reply(failed());
                    return next();
                }
                if (Entry *entry = find(id)) {
                    entry->iconTried = true;
                    if (entry->iconPng != iconPng) {
                        entry->iconPng = iconPng;
                        emit changed();
                    }
                }
                reply(Result::success(idJson(id)));
                next();
            });
    });
}

void BooruRegistry::remove(const QString &id, Reply reply)
{
    enqueue([this, id, reply](std::function<void()> next) {
        if (refuseWrite(reply))
            return next();
        const Entry *e = find(id);
        if (!e) {
            reply(notFound());
            return next();
        }
        if (id == core::kGelbooru || e->isDefault) {
            reply(conflict(id == core::kGelbooru
                               ? QStringLiteral("Gelbooru can't be removed")
                               : QStringLiteral("The default booru can't be removed")));
            return next();
        }
        runWrite(
            backend(), this,
            [id](QSqlDatabase &db) {
                return exec(db, QStringLiteral("delete from boorus where id = ?"), {id});
            },
            [this, id, reply, next](bool ok) {
                if (!ok) {
                    reply(failed());
                    return next();
                }
                m_entries.removeIf([&id](const Entry &e) { return e.profile.id == id; });
                publish();
                const BooruSecretKeys keys = secretKeys(id);
                backend().secrets().apply(
                    [keys](SecretStore &s) {
                        const bool user = s.remove(keys.userId);
                        const bool key = s.remove(keys.apiKey);
                        const bool validated = s.remove(keys.validated);
                        return user && key && validated;
                    },
                    this,
                    [reply, next, id](bool removed) {
                        if (!removed)
                            qCWarning(lcApi)
                                << "The credentials of a removed booru could not be deleted";
                        reply(Result::success(idJson(id)));
                        next();
                    });
            });
    });
}

void BooruRegistry::setEnabled(const QString &id, bool enabled, Reply reply)
{
    enqueue([this, id, enabled, reply](std::function<void()> next) {
        if (refuseWrite(reply))
            return next();
        const Entry *e = find(id);
        if (!e) {
            reply(notFound());
            return next();
        }
        if (e->enabled == enabled) {
            reply(Result::success(idJson(id)));
            return next();
        }
        if (!enabled && e->isDefault) {
            reply(conflict(QStringLiteral("The default booru can't be switched off")));
            return next();
        }
        runWrite(
            backend(), this,
            [id, enabled](QSqlDatabase &db) {
                return exec(db, QStringLiteral("update boorus set enabled = ? where id = ?"),
                            {int(enabled), id});
            },
            [this, id, enabled, reply, next](bool ok) {
                if (!ok) {
                    reply(failed());
                    return next();
                }
                if (Entry *entry = find(id))
                    entry->enabled = enabled;
                publish();
                reply(Result::success(idJson(id)));
                next();
            });
    });
}

void BooruRegistry::setDefault(const QString &id, Reply reply)
{
    enqueue([this, id, reply](std::function<void()> next) {
        if (refuseWrite(reply))
            return next();
        const Entry *e = find(id);
        if (!e) {
            reply(notFound());
            return next();
        }
        if (!e->enabled) {
            reply(Result::badRequest(QStringLiteral("Switch the booru on first")));
            return next();
        }
        if (e->isDefault) {
            reply(Result::success(idJson(id)));
            return next();
        }
        runWrite(
            backend(), this,
            [id](QSqlDatabase &db) {
                return exec(db, QStringLiteral("update boorus set is_default = (id = ?)"), {id});
            },
            [this, id, reply, next](bool ok) {
                if (!ok) {
                    reply(failed());
                    return next();
                }
                for (Entry &entry : m_entries)
                    entry.isDefault = entry.profile.id == id;
                publish();
                reply(Result::success(idJson(id)));
                next();
            });
    });
}

} // namespace panbooru::backend
