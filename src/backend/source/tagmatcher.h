#pragma once

#include "backend/result.h"
#include "backend/source/joinedlookups.h"
#include "core/tagmatch.h"

#include <QHash>
#include <QObject>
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
/// lookup that finds the typed name itself. `context` null: the matcher itself; a caller whose
/// context is gone is not called back, and a lookup without callers stops.
class TagMatcher : public QObject
{
    Q_OBJECT
public:
    using Matches = QHash<QString, core::TagMatch>;
    static constexpr qint64 kMatchTtlMs = 7LL * 24 * 60 * 60 * 1000;
    static constexpr qint64 kMissTtlMs = 24LL * 60 * 60 * 1000;

    TagMatcher(Backend &backend, SourceService &source, QObject *parent = nullptr);

    /// Stored, fresh matches only; nothing is asked. `unknown`: the names without one.
    void cached(const QString &booru, const QStringList &names, QObject *context,
                std::function<void(Matches known, QStringList unknown)> done);
    /// `cached`, then a lookup of each unknown name; the results are stored. `ok` false when the
    /// booru could not be asked for a name: nothing is stored for it, and `matches` lacks it (all
    /// of them when the booru isn't usable).
    void resolve(const QString &booru, const QStringList &names, QObject *context,
                 std::function<void(bool ok, Matches matches)> done);
    /// The user's correction, never stale; an empty `match` removes it. BAD_REQUEST without a
    /// booru or name, or when `match` is not a single plain tag (core::matchableTags).
    void setUserMatch(const QString &booru, const QString &name, const QString &match, Reply reply);

private:
    struct Lookup;
    using LookupPtr = std::shared_ptr<Lookup>;

    /// The steps of one lookup: the stored row, the name itself, its other separator spellings,
    /// the spellings the booru suggests, the names with a qualifier more or less (only when all
    /// of them are known), the typed tag's category.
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
    void store(const LookupPtr &lookup, const core::TagMatch &match);
    /// Ends a lookup that stores nothing. A row stored meanwhile (a correction) is the answer.
    void finishUnstored(const LookupPtr &lookup, bool ok, const core::TagMatch &match = {});
    void finish(const LookupPtr &lookup, bool ok, const core::TagMatch &match = {});

    Backend &m_backend;
    SourceService &m_source;
    JoinedLookups<bool, core::TagMatch> m_lookups{this};
};

} // namespace panbooru::backend
