#include "tagmatcher.h"

#include "backend/backend.h"
#include "backend/log.h"
#include "backend/source/sourceservice.h"
#include "core/postkey.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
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

/// The stored rows of `names` by name, stale ones too.
QHash<QString, StoredMatch> readMatches(QSqlDatabase &db, const QString &booru,
                                        const QStringList &names)
{
    QHash<QString, StoredMatch> out;
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select name, match, how, checked_at from tag_matches "
                             "where source = ? and name in (%1)")
                  .arg(QStringList(names.size(), QStringLiteral("?")).join(QLatin1Char(','))));
    q.addBindValue(booru);
    for (const QString &name : names)
        q.addBindValue(name);
    if (!q.exec())
        return out;
    while (q.next()) {
        const QString how = q.value(2).toString();
        for (const auto &[value, name] : howNames())
            if (name == how)
                out.insert(q.value(0).toString(),
                           {{value, q.value(1).toString()}, q.value(3).toLongLong()});
    }
    return out;
}

/// `name` with all its separators as `_`, as `-`, and without any; those that differ from it.
QStringList separatorSpellings(const QString &name)
{
    static const QRegularExpression separator(QStringLiteral("[ _-]"));
    QStringList out;
    for (const QString &as : {QStringLiteral("_"), QStringLiteral("-"), QString()}) {
        QString spelling = name;
        spelling.replace(separator, as);
        if (!spelling.isEmpty() && spelling != name && !out.contains(spelling))
            out.append(spelling);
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

/// Counts one post shared with `copy`'s booru for each of `referenceTags` that is missing there,
/// and stores the match of a name this settles. Runs in the caller's transaction; false with
/// `error` set when a statement failed.
bool learnFrom(QSqlDatabase &db, const QStringList &referenceTags, const TagMatcher::Copy &copy,
               QString *error)
{
    const auto run = [&db, error](QSqlQuery &q, const QString &sql, const QVariantList &values) {
        q = QSqlQuery(db);
        bool ok = q.prepare(sql);
        for (const QVariant &value : values)
            q.addBindValue(value);
        ok = ok && q.exec();
        if (!ok)
            *error = q.lastError().text();
        return ok;
    };

    QStringList missing;
    const auto rows = readMatches(db, copy.booru, referenceTags);
    for (auto it = rows.cbegin(); it != rows.cend(); ++it)
        if (it->match.how == How::Missing && isPlainTag(it.key()))
            missing.append(it.key());
    if (missing.isEmpty())
        return true;

    QSqlQuery q(db);
    if (!run(q,
             QStringLiteral("insert into tag_evidence_posts (source, md5) values (?, ?) "
                            "on conflict (source, md5) do nothing"),
             {copy.booru, copy.md5}))
        return false;
    if (q.numRowsAffected() == 0) // counted before
        return true;

    QStringList counted{QStringLiteral("")}; // '': the shared posts
    for (const QString &tag : copy.tags)
        if (!referenceTags.contains(tag) && !counted.contains(tag) && isPlainTag(tag))
            counted.append(tag);
    for (const QString &name : std::as_const(missing)) {
        for (const QString &candidate : std::as_const(counted))
            if (!run(q,
                     QStringLiteral("insert into tag_evidence (source, name, candidate, posts) "
                                    "values (?, ?, ?, 1) on conflict (source, name, candidate) "
                                    "do update set posts = posts + 1"),
                     {copy.booru, name, candidate}))
                return false;

        if (!run(q,
                 QStringLiteral("select posts from tag_evidence "
                                "where source = ? and name = ? and candidate = ''"),
                 {copy.booru, name}))
            return false;
        const int shared = q.next() ? q.value(0).toInt() : 0;
        if (shared < TagMatcher::kLearnPosts)
            continue;
        if (!run(q,
                 QStringLiteral("select candidate from tag_evidence where source = ? and name = ? "
                                "and candidate <> '' and posts >= ? limit 2"),
                 {copy.booru, name, TagMatcher::kLearnAgreement * shared}))
            return false;
        QStringList agreed;
        while (q.next())
            agreed.append(q.value(0).toString());
        if (agreed.size() != 1)
            continue;
        if (!run(q,
                 QStringLiteral("update tag_matches set match = ?, how = ?, checked_at = ? "
                                "where source = ? and name = ? and how = 'missing'"),
                 {agreed.first(), howName(How::Learned), QDateTime::currentMSecsSinceEpoch(),
                  copy.booru, name}) ||
            !run(q, QStringLiteral("delete from tag_evidence where source = ? and name = ?"),
                 {copy.booru, name}))
            return false;
    }
    return true;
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
                        std::function<void(Matches known, QStringList unknown)> done)
{
    QStringList unique = names;
    unique.removeDuplicates();
    unique.removeAll(QString());
    if (unique.isEmpty()) {
        done({}, {});
        return;
    }
    auto rows = std::make_shared<QHash<QString, StoredMatch>>();
    m_backend.db().read(
        [booru, unique, rows](QSqlDatabase &db) { *rows = readMatches(db, booru, unique); },
        context ? context : this, [this, booru, unique, rows, done = std::move(done)] {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            Matches known;
            QStringList unknown;
            for (const QString &name : unique) {
                const auto it = rows->constFind(name);
                if (it != rows->constEnd() && it->fresh(now))
                    known.insert(name, it->match);
                else if (const Pause *pause = pauseOf(booru, name); pause && pause->ok)
                    known.insert(name, pause->match);
                else
                    unknown.append(name);
            }
            done(known, unknown);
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
                                                      const QStringList &unknown) {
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
    m_source.tagOn(lookup->booru, lookup->name, lookup->guard,
                   [this, lookup](bool ok, const std::optional<gelbooru::Tag> &tag) {
                       if (!ok)
                           finishUnstored(lookup, false);
                       else if (tag && tag->count > 0)
                           store(lookup, core::pickTagMatch(lookup->name, {}, true, {}));
                       else
                           askSpellings(lookup);
                   },
                   inBackground(lookup));
}

void TagMatcher::askSpellings(const LookupPtr &lookup)
{
    // The suggestions go by prefix, so `hatsune-miku` never finds `hatsune_miku` there.
    askAll(lookup, separatorSpellings(lookup->name),
           [this, lookup](const QList<TagCandidate> &found) {
               if (found.isEmpty())
                   askSuggestions(lookup);
               else
                   store(lookup, core::pickTagMatch(lookup->name, {}, false, found));
           });
}

void TagMatcher::askSuggestions(const LookupPtr &lookup)
{
    m_source.tagCandidatesOn(
        lookup->booru, lookup->name, lookup->guard,
        [this, lookup](bool ok, const QStringList &names, bool) {
            if (!ok) {
                finishUnstored(lookup, false);
                return;
            }
            const QStringList asked = separatorSpellings(lookup->name) << lookup->name;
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
        },
        inBackground(lookup));
}

void TagMatcher::askQualified(const LookupPtr &lookup)
{
    const auto choose = [this, lookup](const QList<TagCandidate> &found) {
        if (found.isEmpty())
            store(lookup, {});
        else
            askCategory(lookup, found);
    };
    const QString base = core::withoutQualifier(lookup->name);
    if (base != lookup->name) {
        askAll(lookup, {base}, choose);
        return;
    }
    m_source.tagCandidatesOn(
        lookup->booru, base + QStringLiteral("_("), lookup->guard,
        [this, lookup, base, choose](bool ok, const QStringList &names, bool complete) {
            if (!ok) {
                finishUnstored(lookup, false);
                return;
            }
            QStringList qualified;
            for (const QString &name : names)
                if (name != base && core::withoutQualifier(name) == base)
                    qualified.append(name);
            // A candidate left out could fit as well: "exactly one" can't be told.
            if (!complete || qualified.size() > kMaxCandidates)
                store(lookup, {});
            else
                askAll(lookup, qualified, choose);
        },
        inBackground(lookup));
}

void TagMatcher::askCategory(const LookupPtr &lookup, const QList<TagCandidate> &candidates)
{
    m_source.lookupTags(
        {lookup->name}, lookup->guard,
        [this, lookup, candidates](const SourceService::TagsResult &r) {
            const QString category = r.tags.isEmpty() ? QString() : r.tags.first().category;
            const TagMatch match = core::pickTagMatch(lookup->name, category, false, candidates);
            // Without Gelbooru's answer a candidate may have been the one: not stored as a miss.
            const bool unanswered = !r.ok || r.unavailable;
            if (match.how == How::Missing && unanswered)
                finishUnstored(lookup, true, lookup->learned.value_or(match));
            else
                store(lookup, match);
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
        m_source.tagOn(
            lookup->booru, round->left.takeFirst(), lookup->guard,
            [this, lookup, round](bool ok, const std::optional<gelbooru::Tag> &tag) {
                --round->out;
                round->ok = round->ok && ok;
                if (tag && tag->count > 0)
                    round->found.append({tag->name, tag->category, tag->count});
                askNext(lookup, round);
            },
            background);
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
        },
        lookup->guard, [this, lookup, stored] { finish(lookup, true, *stored); });
}

void TagMatcher::finishUnstored(const LookupPtr &lookup, bool ok, const TagMatch &match)
{
    auto rows = std::make_shared<QHash<QString, StoredMatch>>();
    m_backend.db().read(
        [lookup, rows](QSqlDatabase &db) {
            *rows = readMatches(db, lookup->booru, {lookup->name});
        },
        lookup->guard, [this, lookup, rows, ok, match] {
            const auto it = rows->constFind(lookup->name);
            if (it != rows->constEnd() && it->fresh(QDateTime::currentMSecsSinceEpoch())) {
                finish(lookup, true, it->match);
                return;
            }
            // A booru switched off meanwhile did not fail: it is asked again once it is back.
            if (ok || m_source.unusableReason(lookup->booru, m_backend.safeMode()).isEmpty()) {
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
            }
        },
        this, [result, reply = std::move(reply)] { reply(*result); });
}

void TagMatcher::learn(const Copy &reference, const QList<Copy> &others)
{
    if (m_backend.inMaintenance())
        return;
    QList<Copy> copies;
    for (const Copy &copy : others)
        if (!copy.booru.isEmpty() && copy.booru != reference.booru && !copy.md5.isEmpty())
            copies.append(copy);
    if (copies.isEmpty())
        return;
    m_backend.db().run([reference, copies](QSqlDatabase &db) {
        QString error;
        bool ok = db.transaction();
        for (const Copy &copy : copies)
            ok = ok && learnFrom(db, reference.tags, copy, &error);
        if (ok && db.commit())
            return;
        if (error.isEmpty())
            error = db.lastError().text();
        db.rollback();
        qCWarning(lcApi) << "Could not learn from a shared post:" << error;
    });
}

} // namespace panbooru::backend
