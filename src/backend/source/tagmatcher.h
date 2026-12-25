#pragma once

#include "backend/result.h"
#include "backend/source/joinedlookups.h"
#include "core/tagmatch.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QObject>
#include <QPair>
#include <QSet>
#include <QStringList>
#include <functional>
#include <memory>

namespace panbooru::backend
{

class Backend;
class SourceService;

/// Which tag of a booru stands for a typed tag (the section "Tag names" of
/// docs/superpowers/specs/2026-12-17-multi-booru-design.md), stored per booru and name in
/// `tag_matches`, misses included.
///
/// A correction of the user's always wins and never goes stale. A miss is fresh for `kMissTtlMs`,
/// any other match for `kMatchTtlMs`. A learned match is replaced only by a correction or by a
/// lookup that finds the typed name itself. A name whose lookup stored nothing is not asked
/// again for `kPauseMs` (in memory): it failed, or it ended in a miss that Gelbooru, unable to
/// tell the category, could not confirm, which then counts as the match. A stored row goes first.
///
/// `context` null: the matcher itself; a caller whose context is gone is not called back, and a
/// lookup without callers stops.
class TagMatcher : public QObject
{
    Q_OBJECT
public:
    using Matches = QHash<QString, core::TagMatch>;
    static constexpr qint64 kMatchTtlMs = 7LL * 24 * 60 * 60 * 1000;
    static constexpr qint64 kMissTtlMs = 24LL * 60 * 60 * 1000;
    static constexpr qint64 kPauseMs = 10LL * 60 * 1000;
    static constexpr int kBackgroundNames = 20; ///< `resolveInBackground`: names per call
    static constexpr qint64 kBackgroundGapMs = 1000; ///< between its requests to one booru

    TagMatcher(Backend &backend, SourceService &source, QObject *parent = nullptr);

    /// Stored, fresh matches and the unconfirmed misses of a pause; nothing is asked.
    /// `unknown`: the names without one. `stale`: the stored matches past their age, misses aside;
    /// their names are not left out of the other two.
    void cached(const QString &booru, const QStringList &names, QObject *context,
                std::function<void(Matches known, QStringList unknown, Matches stale)> done);
    /// `cached`, then a lookup of each unknown name; the results are stored. `ok` false when the
    /// booru could not be asked for a name: nothing is stored for it, and `matches` lacks it (all
    /// of them when the booru isn't usable). Names in a pause are not asked again.
    void resolve(const QString &booru, const QStringList &names, QObject *context,
                 std::function<void(bool ok, Matches matches)> done);
    /// Stores matches for names nothing waits for: the first `kBackgroundNames` of `names` that
    /// are not in a pause, one after another with one request out at a time, each behind every
    /// lookup somebody waits for and `kBackgroundGapMs` after the last one to the same booru, so
    /// that they don't use up the turns of its page requests (GelbooruFetcher). A name that
    /// `resolve` is asked for meanwhile goes on at full speed. Stops at the first failure. Does nothing while an earlier call for the booru is
    /// still at work.
    void resolveInBackground(const QString &booru, const QStringList &names);
    /// The user's correction, never stale; an empty `match` removes it. BAD_REQUEST without a
    /// booru or name, or when `match` is not a single plain tag (core::matchableTags).
    void setUserMatch(const QString &booru, const QString &name, const QString &match, Reply reply);
    struct Copy {
        QString booru;
        QString md5;
        QStringList tags; ///< as the booru writes them
    };
    static constexpr int kLearnPosts = 20; ///< shared files needed with the tag, and without it
    static constexpr double kLearnAgreement = 0.9;
    /// One file seen on several boorus. `reference` is the copy whose names the user types (the
    /// default booru's). Counts, once per booru and file, which tags the booru's copy has when the
    /// reference has a tag stored as missing there (however old the row), and when it lacks one
    /// counted before. That miss becomes a learned match once exactly one tag of the booru is on
    /// `kLearnAgreement` of the files with the typed tag, and the typed tag on as many of the files
    /// with that one. Sends no request.
    ///
    /// A tag that stands for another tag of the reference doesn't count. Refused are a tag that is
    /// the stored match of another name, one that several names would learn at once, and one whose
    /// known category differs.
    ///
    /// The files with a tag of the booru but not the typed one, from before their first common
    /// file, aren't known exactly. They count as the smaller of: all files counted so far that have
    /// the tag there, and all counted without the typed tag since its first. That is an upper
    /// bound, and 0 for a real synonym, which is there on that first file.
    ///
    /// The evidence doesn't record the reference's booru: after the default booru changes, its
    /// counts go on with the new one's tags, and a file counted before is not counted again.
    void learn(const Copy &reference, const QList<Copy> &others);
    /// For tests: pauses `ms` instead of kPauseMs.
    void setPauseMs(qint64 ms) { m_pauseMs = ms; }
    /// For tests: `ms` instead of kBackgroundGapMs.
    void setBackgroundGapMs(qint64 ms) { m_backgroundGapMs = ms; }

private:
    struct Lookup;
    using LookupPtr = std::shared_ptr<Lookup>;
    struct AskRound;
    /// Why a name is not asked again for now.
    struct Pause {
        QDeadlineTimer until;
        bool ok = false;      ///< `match` is the answer; false: the lookup failed
        core::TagMatch match;
    };

    void resolveNames(const QString &booru, const QStringList &names, QObject *context,
                      bool background, std::function<void(bool ok, Matches matches)> done);

    /// The steps of one lookup: the stored row, the name itself, its other spellings (lower case,
    /// separators), the spellings the booru suggests, the names with a qualifier more or less (only
    /// when all of them are known), the typed tag's category.
    void start(const LookupPtr &lookup);
    void askSame(const LookupPtr &lookup);
    void askSpellings(const LookupPtr &lookup);
    void askSuggestions(const LookupPtr &lookup);
    void askQualified(const LookupPtr &lookup);
    void askCategory(const LookupPtr &lookup, const QList<core::TagCandidate> &candidates);
    /// Asks the booru for each name; `done` gets those it has posts for. Any failure fails the
    /// lookup instead: a missing answer could change the choice.
    void askAll(const LookupPtr &lookup, const QStringList &names,
                std::function<void(QList<core::TagCandidate>)> done);
    void askNext(const LookupPtr &lookup, const std::shared_ptr<AskRound> &round);
    /// For the requests of `lookup`: whether only background rounds want it.
    InBackground inBackground(const LookupPtr &lookup) const;
    /// Runs `ask`, which sends a request of `lookup` to `booru`: at once when somebody waits for
    /// the lookup, else at the booru's next background turn.
    void askInTurn(const LookupPtr &lookup, const QString &booru, std::function<void()> ask);
    /// A request of `askInTurn` was answered: the gap counts from here, since it may have waited
    /// in a queue before it was sent.
    void answeredInTurn(const LookupPtr &lookup, const QString &booru);
    void store(const LookupPtr &lookup, const core::TagMatch &match);
    /// Ends a lookup that stores nothing and starts the name's pause. A row stored meanwhile (a
    /// correction) is the answer, and so is an old match the lookup could not refresh.
    void finishUnstored(const LookupPtr &lookup, bool ok, const core::TagMatch &match = {});
    void finish(const LookupPtr &lookup, bool ok, const core::TagMatch &match = {});
    /// The name's pause; null without one.
    const Pause *pauseOf(const QString &booru, const QString &name) const;
    void nextInBackground(const QString &booru, QStringList names);

    Backend &m_backend;
    SourceService &m_source;
    JoinedLookups<bool, core::TagMatch> m_lookups{this};
    QHash<QPair<QString, QString>, Pause> m_pauses; ///< by booru and name
    qint64 m_pauseMs = kPauseMs;
    qint64 m_backgroundGapMs = kBackgroundGapMs;
    QHash<QString, QDeadlineTimer> m_turns; ///< by booru: its next background turn
    /// By booru and name: the request a background lookup holds back until its turn.
    QHash<QPair<QString, QString>, std::function<void()>> m_held;
    QSet<QString> m_background; ///< boorus `resolveInBackground` is at work on
};

} // namespace panbooru::backend
