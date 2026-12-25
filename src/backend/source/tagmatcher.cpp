#include "tagmatcher.h"

#include "backend/backend.h"
#include "backend/log.h"
#include "backend/source/sourceservice.h"
#include "core/postkey.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimer>
#include <optional>

namespace panbooru::backend
{

using core::TagCandidate;
using core::TagMatch;
using How = core::TagMatch::How;

namespace
{

constexpr int kMaxCandidates = 10; ///< suggestions asked for category and count per lookup

const QList<QPair<How, QString>> &howNames()
{
    static const QList<QPair<How, QString>> names = {
        {How::User, QStringLiteral("user")},
        {How::Same, QStringLiteral("same")},
        {How::Folded, QStringLiteral("folded")},
        {How::Qualifier, QStringLiteral("qualifier")},
        {How::Learned, QStringLiteral("learned")},
        {How::Missing, QStringLiteral("missing")},
    };
    return names;
}

QString howName(How how)
{
    for (const auto &[value, name] : howNames())
        if (value == how)
            return name;
    return {};
}

struct StoredMatch {
    TagMatch match;
    qint64 checkedAt = 0;

    bool fresh(qint64 now) const
    {
        if (match.how == How::User)
            return true;
        return now - checkedAt <=
               (match.how == How::Missing ? TagMatcher::kMissTtlMs : TagMatcher::kMatchTtlMs);
    }
};

/// The stored rows of `names` by name, stale ones too. A failed query is logged; it sets `error`.
QHash<QString, StoredMatch> readMatches(QSqlDatabase &db, const QString &booru,
                                        const QStringList &names, QString *error = nullptr)
{
    QHash<QString, StoredMatch> out;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select name, match, how, checked_at from tag_matches "
                             "where source = ? and name in (%1)")
                  .arg(QStringList(names.size(), QStringLiteral("?")).join(QLatin1Char(','))));
    q.addBindValue(booru);
    for (const QString &name : names)
        q.addBindValue(name);
    if (!q.exec()) {
        qCWarning(lcApi) << "Could not read the tag matches:" << q.lastError().text();
        if (error)
            *error = q.lastError().text();
        return out;
    }
    while (q.next()) {
        const QString how = q.value(2).toString();
        for (const auto &[value, name] : howNames())
            if (name == how)
                out.insert(q.value(0).toString(),
                           {{value, q.value(1).toString()}, q.value(3).toLongLong()});
    }
    return out;
}

/// `name` with all its separators as `_`, as `-`, and without any, and with capitals also its
/// lower-case form and that one's; those that differ from it.
QStringList otherSpellings(const QString &name)
{
    static const QRegularExpression separator(QStringLiteral("[ _-]"));
    QStringList out;
    const auto add = [&](const QString &spelling) {
        if (!spelling.isEmpty() && spelling != name && !out.contains(spelling))
            out.append(spelling);
    };
    for (const QString &base : {name, name.toLower()}) {
        add(base);
        for (const QString &as : {QStringLiteral("_"), QStringLiteral("-"), QString()})
            add(QString(base).replace(separator, as));
    }
    return out;
}

bool sameWhenFolded(const QString &a, const QString &b)
{
    return core::foldTagName(a) == core::foldTagName(b);
}

/// One tag that a search can be asked for: no metatag, wildcard or query syntax.
bool isPlainTag(const QString &tag)
{
    return !tag.isEmpty() && core::matchableTags(tag) == QStringList{tag};
}

bool run(QSqlQuery &q, const QVariantList &values, QString *error)
{
    for (const QVariant &value : values)
        q.addBindValue(value);
    const bool ok = q.exec();
    if (!ok)
        *error = q.lastError().text();
    return ok;
}

bool run(QSqlQuery &q, const QString &sql, const QVariantList &values, QString *error)
{
    if (q.prepare(sql))
        return run(q, values, error);
    *error = q.lastError().text();
    return false;
}

/// A name that isn't missing any more needs no evidence.
bool forgetEvidence(QSqlDatabase &db, const QString &booru, const QString &name, QString *error)
{
    QSqlQuery q(db);
    return run(q, QStringLiteral("delete from tag_evidence where source = ? and name = ?"),
               {booru, name}, error);
}

/// The category the local tag store has for `name` on `booru`, else on Gelbooru (as
/// SourceService::lookupTagsOn); "" when neither knows it.
QString knownCategory(QSqlDatabase &db, const QString &booru, const QString &name)
{
    QSqlQuery q(db);
    QString error;
    if (!run(q,
             QStringLiteral("select lower(category) from source_tags where source in (?, ?) "
                            "and name = ? and lower(category) not in ('', 'unknown') "
                            "order by source = ? desc limit 1"),
             {booru, core::kGelbooru, name, booru}, &error))
        qCWarning(lcApi) << "Could not read a tag's category:" << error;
    return q.next() ? q.value(0).toString() : QString();
}

/// Adds 1 to the `posts` of one evidence row with `kCountSql`. A new row's `against` is the smaller
/// of the booru's own count of `candidate` (name '') and the files counted without `name`; 0 for
/// the rows that have neither (a name's '' row, the booru's own).
const QString kCountSql = QStringLiteral(
    "insert into tag_evidence (source, name, candidate, posts, against) values (?, ?, ?, 1, min("
    "coalesce((select posts from tag_evidence where source = ? and name = '' and candidate = ?), "
    "0), "
    "coalesce((select against from tag_evidence where source = ? and name = ? and candidate = ''), "
    "0))) on conflict (source, name, candidate) do update set posts = posts + 1");
bool countOne(QSqlQuery &count, const QString &booru, const QString &name,
              const QString &candidate, QString *error)
{
    return run(count, {booru, name, candidate, booru, candidate, booru, name}, error);
}

/// Counts for `name`, a tag of the reference copy that is missing on `copy`'s booru.
bool countFor(QSqlQuery &count, const QString &name, const QStringList &candidates,
              const TagMatcher::Copy &copy, const QStringList &referenceTags, QString *error)
{
    QSet<QString> others; // the reference's other tags: a spelling of one stands for that one
    for (const QString &tag : referenceTags)
        if (tag != name)
            others.insert(core::foldTagName(tag));
    if (!countOne(count, copy.booru, name, QStringLiteral(""), error))
        return false;
    for (const QString &candidate : candidates)
        if (!others.contains(core::foldTagName(candidate)) &&
            !countOne(count, copy.booru, name, candidate, error))
            return false;
    return true;
}

/// Stores the match of every missing name of `booru` that the evidence settles (TagMatcher::learn).
bool learnSettled(QSqlDatabase &db, const QString &referenceBooru, const QString &booru,
                  QString *error)
{
    QSqlQuery q(db);
    // `cross join` keeps the order: candidates are read only for names with enough files.
    if (!run(q,
             QStringLiteral(
                 "select n.name, min(c.candidate) from tag_evidence n cross join tag_evidence c "
                 "on c.source = n.source and c.name = n.name and c.candidate <> '' "
                 "where n.source = ? and n.name <> '' and n.candidate = '' and n.name in "
                 "(select name from tag_matches where source = ? and how = 'missing') "
                 "and n.posts >= ? and n.against >= ? "
                 "and c.posts >= ? * n.posts and c.posts >= ? * (c.posts + c.against) "
                 "and c.candidate not in (select match from tag_matches where source = ? "
                 "and how <> 'missing' and match is not null) "
                 "group by n.name having count(*) = 1"),
             {booru, booru, TagMatcher::kLearnPosts, TagMatcher::kLearnPosts,
              TagMatcher::kLearnAgreement, TagMatcher::kLearnAgreement, booru},
             error))
        return false;
    QList<QPair<QString, QString>> settled;
    QHash<QString, int> claims; // names per match: it can stand for one of several, but which?
    while (q.next()) {
        settled.append({q.value(0).toString(), q.value(1).toString()});
        ++claims[settled.last().second];
    }
    for (const auto &[name, match] : std::as_const(settled)) {
        if (claims.value(match) > 1)
            continue;
        const QString typed = knownCategory(db, referenceBooru, name);
        const QString found = knownCategory(db, booru, match);
        if (!typed.isEmpty() && !found.isEmpty() && typed != found)
            continue;
        if (!run(q,
                 QStringLiteral("update tag_matches set match = ?, how = ?, checked_at = ? "
                                "where source = ? and name = ? and how = 'missing'"),
                 {match, howName(How::Learned), QDateTime::currentMSecsSinceEpoch(), booru, name},
                 error) ||
            !forgetEvidence(db, booru, name, error))
            return false;
    }
    return true;
}

/// Counts one file that `reference` and `copy` share, and stores what that settles. Runs in the
/// caller's transaction; false with `error` set when a statement failed.
bool learnFrom(QSqlDatabase &db, QSqlQuery &count, const TagMatcher::Copy &reference,
               const TagMatcher::Copy &copy, QString *error)
{
    const auto rows = readMatches(db, copy.booru, reference.tags, error);
    if (!error->isEmpty())
        return false;
    QStringList missing;
    QSet<QString> taken; // the booru's tags that stand for a tag of the reference
    for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
        if (it->match.how != How::Missing)
            taken.insert(it->match.name);
        else if (isPlainTag(it.key()))
            missing.append(it.key());
    }

    QSqlQuery q(db);
    if (missing.isEmpty()) {
        if (!run(q, QStringLiteral("select 1 from tag_evidence where source = ? "
                                   "and name <> '' limit 1"),
                 {copy.booru}, error))
            return false;
        if (!q.next())
            return true;
    }
    if (!run(q,
             QStringLiteral("insert into tag_evidence_posts (source, md5) values (?, ?) "
                            "on conflict (source, md5) do nothing"),
             {copy.booru, copy.md5}, error))
        return false;
    if (q.numRowsAffected() == 0) // counted before
        return true;

    // Against the missing names this file lacks: the file itself ('') and its tags.
    const auto marks = [](qsizetype n) {
        return QStringList(n, QStringLiteral("?")).join(QLatin1Char(','));
    };
    QVariantList values{copy.booru, copy.booru};
    for (const QString &tag : reference.tags)
        values.append(tag);
    values.append(QStringLiteral(""));
    for (const QString &tag : copy.tags)
        values.append(tag);
    if (!run(q,
             QStringLiteral("update tag_evidence set against = against + 1 where source = ? "
                            "and name in (select name from tag_matches where source = ? "
                            "and how = 'missing' and name <> '' and name not in (%1)) "
                            "and candidate in (%2)")
                 .arg(marks(reference.tags.size()), marks(copy.tags.size() + 1)),
             values, error))
        return false;

    QStringList own, candidates; // the booru's tags; those not `taken` that the reference lacks
    for (const QString &tag : copy.tags) {
        if (own.contains(tag) || !isPlainTag(tag))
            continue;
        own.append(tag);
        if (!reference.tags.contains(tag) && !taken.contains(tag))
            candidates.append(tag);
    }
    for (const QString &name : std::as_const(missing))
        if (!countFor(count, name, candidates, copy, reference.tags, error))
            return false;
    // After the names' rows, which start from what was counted before this file.
    for (const QString &tag : std::as_const(own))
        if (!countOne(count, copy.booru, QStringLiteral(""), tag, error))
            return false;
    return learnSettled(db, reference.booru, copy.booru, error);
}

} // namespace

/// One name being looked up on one booru.
struct TagMatcher::Lookup {
    QString booru, name;
    QObject *guard = nullptr; ///< context of every step: valid while a step runs
    std::optional<TagMatch> learned; ///< a stored learned match past its age
};

TagMatcher::TagMatcher(Backend &backend, SourceService &source, QObject *parent)
    : QObject(parent), m_backend(backend), m_source(source)
{
}

void TagMatcher::cached(const QString &booru, const QStringList &names, QObject *context,
                        std::function<void(Matches known, QStringList unknown, Matches stale)> done)
{
    QStringList unique = names;
    unique.removeDuplicates();
    unique.removeAll(QString());
    if (unique.isEmpty()) {
        done({}, {}, {});
        return;
    }
    auto rows = std::make_shared<QHash<QString, StoredMatch>>();
    m_backend.db().read(
        [booru, unique, rows](QSqlDatabase &db) { *rows = readMatches(db, booru, unique); },
        context ? context : this, [this, booru, unique, rows, done = std::move(done)] {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            Matches known, stale;
            QStringList unknown;
            for (const QString &name : unique) {
                const auto it = rows->constFind(name);
                const bool fresh = it != rows->constEnd() && it->fresh(now);
                if (it != rows->constEnd() && !fresh && it->match.how != How::Missing)
                    stale.insert(name, it->match);
                if (fresh)
                    known.insert(name, it->match);
                else if (const Pause *pause = pauseOf(booru, name); pause && pause->ok)
                    known.insert(name, pause->match);
                else
                    unknown.append(name);
            }
            done(known, unknown, stale);
        });
}

void TagMatcher::resolve(const QString &booru, const QStringList &names, QObject *context,
                         std::function<void(bool ok, Matches matches)> done)
{
    resolveNames(booru, names, context, false, std::move(done));
}

void TagMatcher::resolveNames(const QString &booru, const QStringList &names, QObject *context,
                              bool background, std::function<void(bool ok, Matches matches)> done)
{
    if (!m_source.unusableReason(booru, m_backend.safeMode()).isEmpty()) {
        done(false, {});
        return;
    }
    QObject *ctx = context ? context : this;
    cached(booru, names, ctx,
           [this, booru, ctx, background, done = std::move(done)](const Matches &known,
                                                                  const QStringList &unknown,
                                                                  const Matches &) {
               if (unknown.isEmpty()) {
                   done(true, known);
                   return;
               }
               struct Round {
                   qsizetype pending = 0;
                   bool ok = true;
                   Matches matches;
               };
               QStringList asked;
               for (const QString &name : unknown)
                   if (!pauseOf(booru, name))
                       asked.append(name);
               if (asked.isEmpty()) {
                   done(false, known);
                   return;
               }
               auto round = std::make_shared<Round>();
               round->pending = asked.size();
               round->ok = asked.size() == unknown.size();
               round->matches = known;
               for (const QString &name : asked) {
                   QObject *guard = m_lookups.join(
                       {booru, name}, ctx, [round, name, done](bool ok, const TagMatch &match) {
                           if (ok)
                               round->matches.insert(name, match);
                           else
                               round->ok = false;
                           if (--round->pending == 0)
                               done(round->ok, round->matches);
                       },
                       background ? InBackground([] { return true; }) : InBackground());
                   if (!guard && !background) // it may be waiting for a background turn
                       if (const auto ask = m_held.take({booru, name}))
                           ask();
                   if (guard)
                       start(std::make_shared<Lookup>(Lookup{booru, name, guard, {}}));
               }
           });
}

const TagMatcher::Pause *TagMatcher::pauseOf(const QString &booru, const QString &name) const
{
    const auto it = m_pauses.constFind({booru, name});
    return it != m_pauses.constEnd() && !it->until.hasExpired() ? &*it : nullptr;
}

void TagMatcher::resolveInBackground(const QString &booru, const QStringList &names)
{
    if (m_background.contains(booru))
        return;
    QStringList next;
    for (const QString &name : names) {
        if (next.size() == kBackgroundNames)
            break;
        if (!pauseOf(booru, name))
            next.append(name);
    }
    if (next.isEmpty())
        return;
    m_background.insert(booru);
    nextInBackground(booru, next);
}

void TagMatcher::nextInBackground(const QString &booru, QStringList names)
{
    if (names.isEmpty()) {
        m_background.remove(booru);
        return;
    }
    const QString name = names.takeFirst();
    resolveNames(booru, {name}, this, true, [this, booru, names](bool ok, const Matches &) {
        nextInBackground(booru, ok ? names : QStringList());
    });
}

void TagMatcher::start(const LookupPtr &lookup)
{
    // The row again: another lookup may have stored it since the caller read it.
    auto rows = std::make_shared<QHash<QString, StoredMatch>>();
    m_backend.db().read(
        [lookup, rows](QSqlDatabase &db) {
            *rows = readMatches(db, lookup->booru, {lookup->name});
        },
        lookup->guard, [this, lookup, rows] {
            const auto it = rows->constFind(lookup->name);
            if (it != rows->constEnd()) {
                if (it->fresh(QDateTime::currentMSecsSinceEpoch())) {
                    finish(lookup, true, it->match);
                    return;
                }
                if (it->match.how == How::Learned)
                    lookup->learned = it->match;
            }
            askSame(lookup);
        });
}

void TagMatcher::askSame(const LookupPtr &lookup)
{
    askInTurn(lookup, lookup->booru, [this, lookup] {
        m_source.tagOn(lookup->booru, lookup->name, lookup->guard,
                       [this, lookup](bool ok, const std::optional<gelbooru::Tag> &tag) {
                           answeredInTurn(lookup, lookup->booru);
                           if (!ok)
                               finishUnstored(lookup, false);
                           else if (tag && tag->count > 0)
                               store(lookup, core::pickTagMatch(lookup->name, {}, true, {}));
                           else
                               askSpellings(lookup);
                       },
                       inBackground(lookup));
    });
}

void TagMatcher::askSpellings(const LookupPtr &lookup)
{
    // The suggestions go by prefix, so `hatsune-miku` never finds `hatsune_miku` there.
    askAll(lookup, otherSpellings(lookup->name),
           [this, lookup](const QList<TagCandidate> &found) {
               if (found.isEmpty())
                   askSuggestions(lookup);
               else
                   store(lookup, core::pickTagMatch(lookup->name, {}, false, found));
           });
}

void TagMatcher::askSuggestions(const LookupPtr &lookup)
{
    const auto answered = [this, lookup](bool ok, const QStringList &names, bool) {
        answeredInTurn(lookup, lookup->booru);
        if (!ok) {
            finishUnstored(lookup, false);
            return;
        }
        const QStringList asked = otherSpellings(lookup->name) << lookup->name;
        QStringList spellings;
        for (const QString &name : names)
            if (!asked.contains(name) && sameWhenFolded(lookup->name, name))
                spellings.append(name);
        askAll(lookup, spellings.mid(0, kMaxCandidates),
               [this, lookup](const QList<TagCandidate> &found) {
                   if (found.isEmpty())
                       askQualified(lookup);
                   else
                       store(lookup, core::pickTagMatch(lookup->name, {}, false, found));
               });
    };
    askInTurn(lookup, lookup->booru, [this, lookup, answered] {
        m_source.tagCandidatesOn(lookup->booru, lookup->name, lookup->guard, answered,
                                 inBackground(lookup));
    });
}

void TagMatcher::askQualified(const LookupPtr &lookup)
{
    const auto choose = [this, lookup](const QList<TagCandidate> &found) {
        if (found.isEmpty())
            store(lookup, {});
        else
            askCategory(lookup, found);
    };
    const QString lower = lookup->name.toLower(); // as the boorus write their tags
    const QString base = core::withoutQualifier(lower);
    if (base != lower) {
        askAll(lookup, {base}, choose);
        return;
    }
    const auto answered = [this, lookup, base, choose](bool ok, const QStringList &names,
                                                       bool complete) {
        answeredInTurn(lookup, lookup->booru);
        if (!ok) {
            finishUnstored(lookup, false);
            return;
        }
        QStringList qualified;
        for (const QString &name : names)
            if (name.toLower() != base && core::withoutQualifier(name.toLower()) == base)
                qualified.append(name);
        // A candidate left out could fit as well: "exactly one" can't be told.
        if (!complete || qualified.size() > kMaxCandidates)
            store(lookup, {});
        else
            askAll(lookup, qualified, choose);
    };
    askInTurn(lookup, lookup->booru, [this, lookup, base, answered] {
        m_source.tagCandidatesOn(lookup->booru, base + QStringLiteral("_("), lookup->guard,
                                 answered, inBackground(lookup));
    });
}

void TagMatcher::askCategory(const LookupPtr &lookup, const QList<TagCandidate> &candidates)
{
    const auto answered = [this, lookup, candidates](const SourceService::TagsResult &r) {
        answeredInTurn(lookup, core::kGelbooru);
        const QString category = r.tags.isEmpty() ? QString() : r.tags.first().category;
        const TagMatch match = core::pickTagMatch(lookup->name, category, false, candidates);
        // Without Gelbooru's answer a candidate may have been the one: not stored as a miss.
        const bool unanswered = !r.ok || r.unavailable;
        if (match.how == How::Missing && unanswered)
            finishUnstored(lookup, true, lookup->learned.value_or(match));
        else
            store(lookup, match);
    };
    askInTurn(lookup, core::kGelbooru, [this, lookup, answered] {
        m_source.lookupTags({lookup->name.toLower()}, lookup->guard, answered);
    });
}

struct TagMatcher::AskRound {
    QStringList left;
    qsizetype out = 0;
    bool ok = true, finished = false;
    QList<TagCandidate> found;
    std::function<void(QList<TagCandidate>)> done;
};

void TagMatcher::askAll(const LookupPtr &lookup, const QStringList &names,
                        std::function<void(QList<TagCandidate>)> done)
{
    auto round = std::make_shared<AskRound>();
    round->left = names;
    round->done = std::move(done);
    askNext(lookup, round);
}

void TagMatcher::askNext(const LookupPtr &lookup, const std::shared_ptr<AskRound> &round)
{
    const InBackground background = inBackground(lookup);
    // All at once, but one after another in the background.
    while (round->ok && !round->left.isEmpty() && (round->out == 0 || !background())) {
        ++round->out;
        const auto answered = [this, lookup, round](bool ok,
                                                    const std::optional<gelbooru::Tag> &tag) {
            answeredInTurn(lookup, lookup->booru);
            --round->out;
            round->ok = round->ok && ok;
            if (tag && tag->count > 0)
                round->found.append({tag->name, tag->category, tag->count});
            askNext(lookup, round);
        };
        askInTurn(lookup, lookup->booru,
                  [this, lookup, name = round->left.takeFirst(), answered, background] {
                      m_source.tagOn(lookup->booru, name, lookup->guard, answered, background);
                  });
    }
    if (round->out > 0 || round->finished) // an answer that came at once has finished it
        return;
    round->finished = true;
    if (round->ok)
        round->done(round->found);
    else
        finishUnstored(lookup, false);
}

InBackground TagMatcher::inBackground(const LookupPtr &lookup) const
{
    return [this, key = JoinedLookups<bool, TagMatch>::Key{lookup->booru, lookup->name}] {
        return m_lookups.inBackground(key);
    };
}

void TagMatcher::askInTurn(const LookupPtr &lookup, const QString &booru,
                           std::function<void()> ask)
{
    const QPair<QString, QString> key{lookup->booru, lookup->name};
    if (!m_lookups.inBackground(key)) {
        ask();
        return;
    }
    const QDeadlineTimer turn = m_turns.value(booru);
    if (turn.hasExpired()) {
        m_turns.insert(booru, QDeadlineTimer(m_backgroundGapMs));
        ask();
        return;
    }
    m_held.insert(key, std::move(ask));
    // By then a search may have taken the request, or another lookup the turn.
    QTimer::singleShot(turn.remainingTime(), lookup->guard, [this, lookup, booru, key] {
        if (auto held = m_held.take(key))
            askInTurn(lookup, booru, std::move(held));
    });
}

void TagMatcher::answeredInTurn(const LookupPtr &lookup, const QString &booru)
{
    if (m_lookups.inBackground({lookup->booru, lookup->name}))
        m_turns.insert(booru, QDeadlineTimer(m_backgroundGapMs));
}

void TagMatcher::store(const LookupPtr &lookup, const TagMatch &match)
{
    // What the row holds afterwards is the answer: a correction made meanwhile stays, and so does
    // a learned match unless the typed name itself was found.
    auto stored = std::make_shared<TagMatch>(match);
    m_backend.db().run(
        [booru = lookup->booru, name = lookup->name, match, stored](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral(
                "insert into tag_matches (source, name, match, how, checked_at) "
                "values (?, ?, ?, ?, ?) on conflict (source, name) do update set "
                "match = case when how = 'learned' and excluded.how <> 'same' "
                "then match else excluded.match end, "
                "how = case when how = 'learned' and excluded.how <> 'same' "
                "then how else excluded.how end, "
                "checked_at = excluded.checked_at where how <> 'user'"));
            q.addBindValue(booru);
            q.addBindValue(name);
            q.addBindValue(match.how == How::Missing ? QVariant(QMetaType::fromType<QString>())
                                                     : QVariant(match.name));
            q.addBindValue(howName(match.how));
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            if (!q.exec())
                qCWarning(lcApi) << "Could not store a tag match:" << q.lastError().text();
            const auto rows = readMatches(db, booru, {name});
            if (const auto it = rows.constFind(name); it != rows.constEnd())
                *stored = it->match;
            QString error;
            if (stored->how != How::Missing && !forgetEvidence(db, booru, name, &error))
                qCWarning(lcApi) << "Could not delete a tag's evidence:" << error;
        },
        lookup->guard, [this, lookup, stored] { finish(lookup, true, *stored); });
}

void TagMatcher::finishUnstored(const LookupPtr &lookup, bool answered, const TagMatch &answer)
{
    auto rows = std::make_shared<QHash<QString, StoredMatch>>();
    m_backend.db().read(
        [lookup, rows](QSqlDatabase &db) {
            *rows = readMatches(db, lookup->booru, {lookup->name});
        },
        lookup->guard, [this, lookup, rows, answered, answer] {
            const auto it = rows->constFind(lookup->name);
            if (it != rows->constEnd() && it->fresh(QDateTime::currentMSecsSinceEpoch())) {
                finish(lookup, true, it->match);
                return;
            }
            // What was found before stays in use until a lookup succeeds. The row keeps its age, so
            // the name is asked again after the pause.
            const bool keep = it != rows->constEnd() && it->match.how != How::Missing;
            const bool ok = answered || keep;
            const TagMatch match = keep ? it->match : answer;
            // A booru switched off meanwhile did not fail: it is asked again once it is back.
            if (answered || m_source.unusableReason(lookup->booru, m_backend.safeMode()).isEmpty()) {
                m_pauses.removeIf([](const auto &p) { return p.value().until.hasExpired(); });
                m_pauses.insert({lookup->booru, lookup->name},
                                {QDeadlineTimer(m_pauseMs), ok, match});
            }
            finish(lookup, ok, match);
        });
}

void TagMatcher::finish(const LookupPtr &lookup, bool ok, const TagMatch &match)
{
    m_lookups.finish({lookup->booru, lookup->name}, lookup->guard, ok, match);
}

void TagMatcher::setUserMatch(const QString &booru, const QString &name, const QString &match,
                              Reply reply)
{
    if (m_backend.inMaintenance()) {
        reply(Result::maintenance());
        return;
    }
    const QString tag = match.trimmed();
    const bool plain = tag.isEmpty() || isPlainTag(tag);
    if (booru.isEmpty() || name.isEmpty() || !plain) {
        reply(Result::badRequest(QStringLiteral("Not a single tag")));
        return;
    }
    auto result = std::make_shared<Result>(Result::success());
    m_backend.db().run(
        [booru, name, tag, result](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (tag.isEmpty()) {
                q.prepare(QStringLiteral(
                    "delete from tag_matches where source = ? and name = ? and how = 'user'"));
                q.addBindValue(booru);
                q.addBindValue(name);
            } else {
                q.prepare(QStringLiteral(
                    "insert into tag_matches (source, name, match, how, checked_at) "
                    "values (?, ?, ?, 'user', ?) on conflict (source, name) do update set "
                    "match = excluded.match, how = excluded.how, "
                    "checked_at = excluded.checked_at"));
                q.addBindValue(booru);
                q.addBindValue(name);
                q.addBindValue(tag);
                q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            }
            if (!q.exec()) {
                qCWarning(lcApi) << "Could not store a tag correction:" << q.lastError().text();
                *result = Result::internal(q.lastError().text());
                return;
            }
            QString error;
            if (!tag.isEmpty() && !forgetEvidence(db, booru, name, &error))
                qCWarning(lcApi) << "Could not delete a tag's evidence:" << error;
        },
        this, [result, reply = std::move(reply)] { reply(*result); });
}

void TagMatcher::learn(const Copy &typed, const QList<Copy> &others)
{
    if (m_backend.inMaintenance())
        return;
    Copy reference = typed;
    reference.tags.removeAll(QString()); // a null one would make `not in` match nothing
    QList<Copy> copies;
    for (const Copy &copy : others)
        if (!copy.booru.isEmpty() && copy.booru != reference.booru && !copy.md5.isEmpty())
            copies.append(copy);
    if (copies.isEmpty())
        return;
    m_backend.db().run([reference, copies](QSqlDatabase &db) {
        QString error;
        bool ok = db.transaction();
        QSqlQuery count(db); // prepared once: it runs for every tag of every copy
        if (ok && !count.prepare(kCountSql)) {
            error = count.lastError().text();
            ok = false;
        }
        for (const Copy &copy : copies)
            ok = ok && learnFrom(db, count, reference, copy, &error);
        if (ok && db.commit())
            return;
        if (error.isEmpty())
            error = db.lastError().text();
        db.rollback();
        qCWarning(lcApi) << "Could not learn from a shared post:" << error;
    });
}

} // namespace panbooru::backend
