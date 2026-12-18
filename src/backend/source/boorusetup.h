#pragma once

#include "backend/backend.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/gelboorunormalize.h"
#include "core/booruprofile.h"

#include <QPointer>
#include <QString>
#include <functional>
#include <memory>

namespace panbooru::backend
{

class BooruRegistry;

/// Adds a booru by the address the user typed. The site is tried first (the probe), and only a
/// site that answered like a Gelbooru-engine booru is stored, with its credentials when given.
///
/// The probe, at most eight requests, each with the fetcher's normal timeouts and replies capped
/// at 1 MiB: 20 posts without a key. A site that answers an authentication error is asked again
/// with the typed key (`needsKey`); one that answers without a key but got a typed one is asked
/// for one post with it, so a key is always tested before it is stored. A 401 or 403 that is not
/// such an error, and anything but a `<posts>` reply with posts, is NOT_A_BOORU. Then a tag a
/// from one post that a second post lacks and a tag b from the second that the first lacks, each
/// counted alone, and `( a ~ b )`, then `{a ~ b}`: an OR style counts only when the OR's count is
/// above the larger tag's and at most both together (no such pair: no OR); `rating:general` with
/// `limit=1` (`hasGeneral` when the post it returns is General); the favicon (at most 256 KiB;
/// only ICO, PNG, GIF, BMP or JPEG frames of at most 256 px, decoded on a pool thread and stored
/// as a 32 px PNG; any failure: no icon). A known site keeps its table name and API host; the
/// measured `orStyle`, `hasGeneral` and `needsKey` replace the table's. What isn't proven counts
/// as unsupported. A rate limit or an unreachable site at any step fails the add. While it runs
/// the candidate is BooruRegistry's probe, the only way the fetcher may reach it; the probe is
/// cleared on every outcome, on `stop` and on destruction.
///
/// Typed credentials never reach the secret store before the booru is added: they are written
/// (`secretKeys`, `validated` "1") once BooruRegistry::add succeeded; if that write fails the
/// booru is removed again. A booru whose add comes back after `stop` is removed again too.
/// A favicon as a 32 px PNG, or empty. Only ICO, PNG, GIF, BMP and JPEG, told apart by their
/// content, are decoded, with the format pinned, and a frame only when its real size, read
/// first, is at most 256 px a side: for an ICO each entry is checked from its own data (an
/// embedded PNG's IHDR, a bitmap's header), never from the directory. Bounded and thread-safe;
/// BooruSetup runs it on a pool thread.
QByteArray booruIconPng(const QByteArray &body);

class BooruSetup : public Service
{
    Q_OBJECT
public:
    explicit BooruSetup(Backend &backend);
    ~BooruSetup() override;
    void stop() override;

    /// Finds the profile and adds the booru. Data: {id}. Errors: BAD_REQUEST (address, or only
    /// half a key), CONFLICT (already there, overlapping an added booru, or another add still
    /// running), SOURCE_AUTH_REQUIRED (needs or rejects a key), RATE_LIMITED, UPSTREAM_*,
    /// NOT_A_BOORU, SECRET_UNAVAILABLE (the key could not be stored; nothing was added).
    void add(const QString &address, const QString &userId, const QString &apiKey, Reply reply);

    bool busy() const { return m_run != nullptr; }

    /// Fetches the booru's favicon again (as for `add`) and stores it through
    /// BooruRegistry::setIcon, which emits `changed`. Data: {id}. NOT_FOUND for an unknown id;
    /// any other failure (no icon, not decodable) stores an empty icon: tried, none.
    void refreshIcon(const QString &id, Reply reply);
    /// Once per run of the app (later calls do nothing): `refreshIcon` in the background for each
    /// enabled booru whose icon was never tried (Gelbooru until its first fetch). Failures are
    /// silent and remembered: the letter tile stays, and no later start asks again. The app calls
    /// it at start; tests don't, so they never reach a real site.
    void fetchMissingIcons();

private:
    struct Run;
    void probe();
    /// The reply to the typed key: true when the site answered with posts. Otherwise the run
    /// ends (rejected, not a booru, or the upstream failure). `measureNext`: go on with its posts.
    bool checkKey(const UpstreamResult &u, bool measureNext);
    /// The OR and General tests, from the posts of the first reply.
    void measure(const QList<gelbooru::Post> &posts);
    void countTags();
    void tryOr(int attempt);
    void tryGeneral();
    void fetchIcon();
    /// `https://<siteHost>/favicon.ico` decoded to a 32 px PNG (empty on any failure).
    void fetchFavicon(const QString &siteHost, std::function<void(QByteArray)> done);
    void store(QByteArray iconPng);
    /// Clears the probe, ends the run and answers.
    void finish(const Result &result);
    /// `params` on the candidate's API, as XML, with `Run::sent` (none when empty); `done` only
    /// while the run that asked is still the current one.
    void ask(const Params &params, std::function<void(UpstreamResult)> done);

    QPointer<BooruRegistry> m_registry;
    std::unique_ptr<Run> m_run;
    /// Bumped per run, so a reply that arrives after its run ended is dropped.
    quint64 m_generation = 0;
    bool m_iconsAsked = false;
};

} // namespace panbooru::backend
