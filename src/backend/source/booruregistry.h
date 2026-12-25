#pragma once

#include "backend/backend.h"
#include "core/booruprofile.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <deque>
#include <functional>
#include <optional>

namespace panbooru::backend
{

struct DestinationOptions;

/// The boorus the app knows, stored in `boorus` (one row each; Gelbooru's profile is `{}` and
/// means core::gelbooruProfile()). The one place that decides which sites the fetcher may contact:
/// every change sets `SafeFetcher::setDestinations` to Gelbooru, then the other boorus by
/// position, then the probe candidate. An enabled booru gets its full destinations; a switched-off
/// one only its media (saved posts still download); a removed one nothing.
///
/// State lives on the GUI thread; SQL runs on the DB thread. Until the first load finished the
/// registry answers with Gelbooru alone; operations that arrive earlier run after it, one at a
/// time in arrival order. `changed` fires once the state and the fetcher's destinations are
/// updated. A stored row whose profile can't be read, or whose hosts overlap a booru read before
/// it, is skipped (and logged without its contents). Exactly one booru is the default: when the
/// stored data has none, several or a switched-off one, Gelbooru, else the first enabled one.
class BooruRegistry : public Service
{
    Q_OBJECT
public:
    struct Entry {
        core::BooruProfile profile;
        bool enabled = true;
        bool isDefault = false;
        QByteArray iconPng; ///< As given to `add` or `setIcon`; empty when none.
        /// Its icon was fetched once (`add`, `setIcon`), whether or not that gave one; Gelbooru
        /// starts without. Stored as an empty, non-NULL icon.
        bool iconTried = false;
    };

    explicit BooruRegistry(Backend &backend);
    void start() override;

    /// Gelbooru first, then by position.
    QList<Entry> entries() const;
    std::optional<core::BooruProfile> profile(const QString &id) const;
    /// Enabled; with `needsKey` both the user id and API key are stored and readable, or still
    /// being read (`SecretStore::pending`: requests wait for them). With `safe` only Gelbooru:
    /// a safe workspace searches no other booru.
    /// Gelbooru keeps its rule: searchable without a key. `changed` fires once pending keys are in.
    bool usable(const QString &id, bool safe) const;
    /// The default when it is usable, else the first usable booru; empty when none is.
    QString defaultBooru(bool safe) const;

    /// Adds an enabled booru after the others: `{id}`. CONFLICT for Gelbooru's id, an id already
    /// added or still stored in a row skipped at load, or a site or API host that equals,
    /// contains or is contained in (at a label boundary) a host of an added booru (Gelbooru
    /// included) or of a row skipped at load (its id for an unreadable row). BAD_REQUEST for a
    /// profile that does not survive core::profileToJson / core::profileFromJson unchanged.
    /// `iconPng` is stored as given, and the icon counts as tried (the add fetched it).
    void add(const core::BooruProfile &profile, const QByteArray &iconPng, Reply reply);
    /// Stores the booru's icon (Gelbooru's too; empty: the fetch failed) and marks it tried;
    /// emits `changed` when the icon differs: `{id}`. NOT_FOUND for an unknown id.
    void setIcon(const QString &id, const QByteArray &iconPng, Reply reply);
    /// Deletes the booru's row and its three secrets (`secretKeys`); saved posts stay. CONFLICT
    /// for Gelbooru and for the default, NOT_FOUND for an unknown id.
    void remove(const QString &id, Reply reply);
    /// CONFLICT when switching off the default, NOT_FOUND for an unknown id.
    void setEnabled(const QString &id, bool enabled, Reply reply);
    /// BAD_REQUEST unless enabled, NOT_FOUND for an unknown id.
    void setDefault(const QString &id, Reply reply);
    /// Runs `fn` once loaded (at once when already loaded).
    void whenLoaded(std::function<void()> fn);

    /// A site being tried before it is added: its destinations go after the stored boorus until
    /// cleared with nullopt (always allowed). Stores nothing. False (and no probe) before the
    /// first load has finished (callers wait with `whenLoaded`), for a candidate with Gelbooru's
    /// id, one that `add` would refuse as BAD_REQUEST, or one whose hosts overlap a stored
    /// booru's (as for `add`: switched-off boorus and rows skipped at load included). The overlap
    /// is checked again whenever the destinations are computed: a probe that overlaps a booru
    /// added later (the probed booru itself included) is dropped.
    bool setProbe(std::optional<core::BooruProfile> candidate);
    /// A booru's credentials were saved or cleared: emits `changed`, as `usable` may differ.
    void credentialsChanged();
    /// Emits `changed` once the boorus' keys now being read are in (nothing when none is). For
    /// whoever starts a read (`SecretStore::retryUnreadable`). One wait at a time.
    void watchPendingKeys();

signals:
    void changed();

private:
    using Op = std::function<void(std::function<void()> next)>;
    /// Runs `op` after the load and after every op queued before it.
    void enqueue(Op op);
    void runNext();
    void load(std::function<void()> next);
    /// Pushes the destinations and secret preloads, then emits `changed`.
    void publish();
    void pushDestinations();
    QList<DestinationOptions> destinations() const;
    const Entry *find(const QString &id) const;
    Entry *find(const QString &id);

    /// True when a host of `profile` overlaps one of a booru or of a row skipped at load.
    bool hostsTaken(const core::BooruProfile &profile) const;

    QList<Entry> m_entries;
    /// Rows skipped at load that still sit in the table: their ids and hosts stay taken.
    struct Hidden {
        QString id;
        QStringList hosts;
    };
    QList<Hidden> m_hidden;
    std::optional<core::BooruProfile> m_probe;
    bool m_started = false;
    bool m_loaded = false;
    bool m_watchingKeys = false;
    bool m_running = false;
    std::deque<Op> m_ops;
};

} // namespace panbooru::backend
