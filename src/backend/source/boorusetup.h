#pragma once

#include "backend/backend.h"
#include "backend/source/gelbooruclient.h"
#include "core/booruprofile.h"

#include <QPointer>
#include <QString>
#include <memory>

namespace panbooru::backend
{

class BooruRegistry;

/// Adds a booru by the address the user typed. The site is tried first (the probe), and only a
/// site that answered like a Gelbooru-engine booru is stored, with its credentials when given.
///
/// The probe, at most eight requests, each with the fetcher's normal timeouts: 20 posts without a
/// key (again with the typed key when the site wants one); then two different tags from two of
/// those posts, each counted alone, and `( a ~ b )`, then `{a ~ b}`: an OR style counts only when
/// the OR's count is at least the larger tag's, at most the sum of both and above zero;
/// `rating:general` with `limit=1` (`hasGeneral` when the post it returns is General); the
/// favicon (at most 256 KiB, decoded with QImage, stored as a 32 px PNG; any failure: no icon).
/// A known site keeps its table name and API host; the measured `orStyle`, `hasGeneral` and
/// `needsKey` replace the table's. What isn't proven counts as unsupported. While it runs the
/// candidate is BooruRegistry's probe, the only way the fetcher may reach it; the probe is
/// cleared on every outcome, on `stop` and on destruction.
///
/// Typed credentials never reach the secret store before the booru is added: they are written
/// (`secretKeys`, `validated` "1" when the site checked them, else "0") once
/// BooruRegistry::add succeeded; if that write fails the booru is removed again.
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

private:
    struct Run;
    void probe();
    void countTags();
    void tryOr(int attempt);
    void tryGeneral();
    void fetchIcon();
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
};

} // namespace panbooru::backend
