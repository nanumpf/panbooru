#include "sourceservice.h"

#include "backend/source/booruregistry.h"
#include "core/postkey.h"

#include <QDateTime>
#include <QJsonArray>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>
#include <algorithm>
#include <memory>

// SourceService: tag metadata (the `source_tags` cache and the single-tag lookups of the boorus
// other than Gelbooru) and suggestions.

namespace panbooru::backend
{

namespace
{

constexpr qint64 kTagTtlMs = 24 * 60 * 60 * 1000;
constexpr int kTagChunk = 100;
constexpr int kMaxTagRequests = 4; ///< single-tag lookups out at once per booru
constexpr int kMaxTagNamesPerCall = 100; ///< single-tag lookups one call may start
constexpr int kMaxQueuedTags = 400;      ///< single-tag lookups waiting per booru
constexpr int kMaxSuggestions = 10;
constexpr int kGelbooruCandidates = 20;    ///< asked of Gelbooru as `limit`
constexpr int kAutocompleteCandidates = 10; ///< the most autocomplete.php lists

QString placeholders(int n)
{
    QStringList p;
    for (int i = 0; i < n; ++i)
        p << QStringLiteral("?");
    return p.join(QLatin1Char(','));
}

/// Whether `json` is a tag list, be it empty (Gelbooru then sends only "@attributes"). Anything
/// else (an error object, an empty array, posts) says nothing about a tag.
bool isTagReply(const QJsonValue &json)
{
    const QJsonObject o = json.toObject();
    return o.contains(QStringLiteral("tag")) ||
           (o.contains(QStringLiteral("@attributes")) && !o.contains(QStringLiteral("post")));
}

/// `u`, as a failure when it is no answer to a tag request.
UpstreamResult checkedTagReply(UpstreamResult u)
{
    if (u.ok && !isTagReply(u.json)) {
        u.ok = false;
        u.reason = UpstreamResult::Reason::Invalid;
    }
    return u;
}

/// The tag `name` in the reply to its `name=` request (the older boorus answer a confusing one
/// with unrelated tags). A miss has the category "" rather than null: the column is not null.
gelbooru::Tag tagNamed(const QString &name, const QJsonValue &json)
{
    gelbooru::Tag found{name, QStringLiteral(""), 0};
    for (const gelbooru::Tag &t : gelbooru::normalizeTags(json))
        if (t.name == name && !t.category.isEmpty())
            found = t;
    return found;
}

void storeTags(QSqlDatabase &db, const QString &booru, const QList<gelbooru::Tag> &tags)
{
    const qint64 at = QDateTime::currentMSecsSinceEpoch();
    db.transaction();
    QSqlQuery q(db);
    q.prepare(QStringLiteral("insert into source_tags (source, name, category, count, fetched_at) "
                             "values (?, ?, ?, ?, ?) on conflict (source, name) do update "
                             "set category = excluded.category, count = excluded.count, "
                             "fetched_at = excluded.fetched_at"));
    for (const gelbooru::Tag &t : tags) {
        q.addBindValue(booru);
        q.addBindValue(t.name);
        q.addBindValue(t.category);
        q.addBindValue(t.count);
        q.addBindValue(at);
        q.exec();
    }
    db.commit();
}

/// Answers `reply` with `fallback`, queued on `context`, when it is destroyed unanswered (the
/// TagSafety of a dropped booru never calls back).
struct GuardedReply {
    Reply reply;
    QPointer<QObject> context;
    Result fallback;
    bool answered = false;
    ~GuardedReply()
    {
        if (!answered && context)
            QMetaObject::invokeMethod(
                context, [reply = reply, fallback = fallback] { reply(fallback); },
                Qt::QueuedConnection);
    }
};

} // namespace

void SourceService::lookupTags(const QStringList &names, QObject *context,
                               std::function<void(TagsResult)> done)
{
    lookupTagsOn(core::kGelbooru, names, context, std::move(done));
}

bool SourceService::lookupTag(const std::shared_ptr<Booru> &b, const TagRequest &request,
                              QObject *context, std::function<void(UpstreamResult)> done,
                              InBackground background)
{
    const auto it = b->tagLookups.find(request);
    if (it != b->tagLookups.end()) {
        it->append({context, std::move(done), std::move(background)});
        return true;
    }
    const bool now = b->tagRequests < kMaxTagRequests;
    if (!now && b->tagQueue.size() >= size_t(kMaxQueuedTags))
        return false;
    b->tagLookups.insert(request, {TagWaiter{context, std::move(done), std::move(background)}});
    if (now)
        sendTagLookup(b, request);
    else
        b->tagQueue.push_back(request);
    return true;
}

void SourceService::sendQueuedTagLookups(const std::shared_ptr<Booru> &b)
{
    const auto askedFor = [&b](const TagRequest &request, bool waiting) {
        const QList<TagWaiter> waiters = b->tagLookups.value(request);
        return std::any_of(waiters.cbegin(), waiters.cend(), [waiting](const TagWaiter &w) {
            return w.context && !(waiting && w.background && w.background());
        });
    };
    while (b->tagRequests < kMaxTagRequests && !b->tagQueue.empty()) {
        auto next = std::find_if(b->tagQueue.begin(), b->tagQueue.end(),
                                 [&](const TagRequest &r) { return askedFor(r, true); });
        if (next == b->tagQueue.end())
            next = b->tagQueue.begin();
        const TagRequest request = *next;
        b->tagQueue.erase(next);
        if (askedFor(request, false))
            sendTagLookup(b, request);
        else // every caller is gone: nothing to ask
            b->tagLookups.remove(request);
    }
}

void SourceService::sendTagLookup(const std::shared_ptr<Booru> &b, const TagRequest &request)
{
    ++b->tagRequests;
    // Sent on this service, whatever the callers' contexts: the queue must always move on.
    const auto answered = [this, b, request](UpstreamResult u) {
        --b->tagRequests;
        const bool suggestions = request.prefix && b != m_gelbooru; // autocomplete.php
        finishTagLookup(b, request, suggestions ? u : checkedTagReply(u));
        sendQueuedTagLookups(b);
    };
    if (!request.prefix)
        b->client->request({{"s", "tag"}, {"q", "index"}, {"name", request.text}}, this, answered);
    else if (b == m_gelbooru)
        b->client->request({{"s", "tag"},
                            {"q", "index"},
                            {"name_pattern", gelbooru::tagPrefix(request.text)},
                            {"orderby", "count"},
                            {"limit", QString::number(kGelbooruCandidates)}},
                           this, answered);
    else
        b->client->requestAutocomplete(request.text, this, answered);
}

void SourceService::finishTagLookup(const std::shared_ptr<Booru> &b, const TagRequest &request,
                                    const UpstreamResult &u)
{
    for (const TagWaiter &w : b->tagLookups.take(request))
        if (w.context)
            w.done(u);
}

QJsonObject SourceService::tagJson(const gelbooru::Tag &t)
{
    return QJsonObject{{"name", t.name},
                       {"category", t.category},
                       {"count", t.count < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(t.count)}};
}

void SourceService::lookupTagsOn(const QString &id, const QStringList &names, QObject *context,
                                 std::function<void(TagsResult)> done, TagAsker asker)
{
    // A booru that can't be asked (off, removed, no key, not in a safe workspace) still serves its
    // cache: file-name templates and the library tag refresh keep their categories.
    const bool canAsk = usableFor(asker, id);
    QStringList unique;
    for (const QString &n : names)
        if (!n.isEmpty() && !unique.contains(n))
            unique << n;
    if (unique.size() > 500)
        unique = unique.mid(0, 500);
    if (unique.isEmpty()) {
        TagsResult r;
        r.ok = true;
        done(r);
        return;
    }
    struct Cached {
        QString category; ///< "" for a cached miss
        qint64 count = 0; ///< -1: unknown
        qint64 fetchedAt = 0;
    };
    // This booru's rows, and Gelbooru's for the categories another booru may reuse.
    auto cached = std::make_shared<QHash<QString, Cached>>();
    auto gelbooruCached = std::make_shared<QHash<QString, Cached>>();
    backend().db().read(
        [id, unique, cached, gelbooruCached](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select source, name, category, count, fetched_at from "
                                     "source_tags where source in (?, 'gelbooru') and name in (") +
                      placeholders(int(unique.size())) + QLatin1Char(')'));
            q.addBindValue(id);
            for (const QString &n : unique)
                q.addBindValue(n);
            if (q.exec())
                while (q.next())
                    (q.value(0).toString() == id ? cached : gelbooruCached)
                        ->insert(q.value(1).toString(), {q.value(2).toString(),
                                                         q.value(3).toLongLong(),
                                                         q.value(4).toLongLong()});
        },
        context ? context : this,
        [this, id, canAsk, unique, cached, gelbooruCached, context,
         done = std::move(done)]() mutable {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const bool gelbooru = id == core::kGelbooru;
            if (!canAsk) {
                // Whatever is cached, stale or not; the rest unknown. Nothing is asked or stored.
                TagsResult r;
                r.ok = true;
                r.unavailable = true;
                for (const QString &n : unique) {
                    const auto it = cached->constFind(n);
                    const auto g = gelbooruCached->constFind(n);
                    if (it != cached->constEnd()) {
                        if (!it->category.isEmpty()) // a cached miss: no such tag
                            r.tags.push_back({n, it->category, it->count});
                    } else if (!gelbooru && g != gelbooruCached->constEnd() &&
                               !g->category.isEmpty()) {
                        r.tags.push_back({n, g->category, -1});
                    } else {
                        r.tags.push_back({n, QStringLiteral("unknown"), -1});
                    }
                }
                done(r);
                return;
            }
            QStringList refresh;
            QHash<QString, gelbooru::Tag> reused; // categories taken from Gelbooru's cache
            for (const QString &n : unique) {
                const auto it = cached->constFind(n);
                if (it != cached->constEnd() && now - it->fetchedAt <= kTagTtlMs)
                    continue;
                if (const auto g = gelbooruCached->constFind(n);
                    !gelbooru && g != gelbooruCached->constEnd() && !g->category.isEmpty())
                    reused.insert(n, {n, g->category, -1});
                else
                    refresh << n;
            }
            // `capped`: names over a lookup cap, unknown (and not stored) unless cached.
            auto present = [unique, cached](const QHash<QString, gelbooru::Tag> &fresh,
                                            const QSet<QString> &capped) {
                QList<gelbooru::Tag> out;
                for (const QString &n : unique) {
                    if (fresh.contains(n)) {
                        if (!fresh.value(n).category.isEmpty())
                            out.append(fresh.value(n));
                    } else if (cached->contains(n) && !cached->value(n).category.isEmpty()) {
                        out.push_back({n, cached->value(n).category, cached->value(n).count});
                    } else if (capped.contains(n)) {
                        out.push_back({n, QStringLiteral("unknown"), -1});
                    }
                }
                return out;
            };
            if (refresh.isEmpty() && reused.isEmpty()) {
                TagsResult r;
                r.ok = true;
                r.tags = present({}, {});
                done(r);
                return;
            }
            struct Round {
                int pending = 0;
                QHash<QString, gelbooru::Tag> fresh; ///< `category` "" for a miss
                QSet<QString> capped;
                QSet<QString> unanswered;
                UpstreamResult failure;
                bool failed = false;
                bool finished = false; ///< answers can arrive synchronously (no fetcher)
            };
            auto round = std::make_shared<Round>();
            round->fresh = reused;
            const std::shared_ptr<Booru> b = booru(id);
            auto finished = std::make_shared<std::function<void()>>();
            *finished = [this, id, unique, round, present, done, context]() {
                if (round->finished)
                    return;
                round->finished = true;
                TagsResult r;
                r.tags = present(round->fresh, round->capped);
                r.ok = !round->failed || !r.tags.isEmpty();
                r.upstream = round->failure;
                if (round->failed) {
                    QSet<QString> known; // also by a stale row
                    for (const gelbooru::Tag &t : std::as_const(r.tags))
                        known.insert(t.name);
                    for (const QString &n : unique)
                        if (round->unanswered.contains(n) && !known.contains(n))
                            r.unanswered << n;
                }
                if (round->fresh.isEmpty()) {
                    done(r);
                    return;
                }
                const QList<gelbooru::Tag> toStore = round->fresh.values();
                backend().db().run(
                    [id, toStore](QSqlDatabase &db) { storeTags(db, id, toStore); },
                    context ? context : this, [r, done] { done(r); });
            };
            const auto failed = [round](const UpstreamResult &u, const QStringList &names) {
                round->unanswered += QSet<QString>(names.cbegin(), names.cend());
                if (!round->failed) {
                    round->failed = true;
                    round->failure = u;
                }
            };
            if (refresh.isEmpty() || !b) {
                if (!refresh.isEmpty()) {
                    UpstreamResult u;
                    u.reason = UpstreamResult::Reason::Unavailable;
                    failed(u, refresh);
                }
                (*finished)();
                return;
            }
            if (gelbooru) {
                const qsizetype chunks = (refresh.size() + kTagChunk - 1) / kTagChunk;
                round->pending = int(chunks);
                for (qsizetype i = 0; i < refresh.size(); i += kTagChunk) {
                    const QStringList chunk = refresh.mid(i, kTagChunk);
                    const QString joined = chunk.join(QLatin1Char(' '));
                    b->client->request({{"s", "tag"}, {"q", "index"}, {"names", joined}},
                                       context ? context : this,
                                       [round, finished, failed, chunk](UpstreamResult reply) {
                                           const UpstreamResult u = checkedTagReply(reply);
                                           if (u.ok) {
                                               for (const gelbooru::Tag &t :
                                                    gelbooru::normalizeTags(u.json))
                                                   if (!t.name.isEmpty())
                                                       round->fresh.insert(t.name, t);
                                           } else {
                                               failed(u, chunk);
                                           }
                                           if (--round->pending == 0)
                                               (*finished)();
                                       });
                }
                return;
            }
            // The other boorus ignore `names=`: one `name=` each, filtered to the tag asked for,
            // shared with other callers asking for the same name.
            QObject *ctx = context ? context : this;
            round->pending = int(refresh.size());
            for (qsizetype i = 0; i < refresh.size(); ++i) {
                const QString &name = refresh.at(i);
                const auto answer = [name, round, finished, failed](UpstreamResult u) {
                    if (u.ok) {
                        round->fresh.insert(name, tagNamed(name, u.json));
                    } else {
                        failed(u, {name});
                    }
                    if (--round->pending == 0)
                        (*finished)();
                };
                if (i >= kMaxTagNamesPerCall || !lookupTag(b, {name}, ctx, answer)) {
                    round->capped.insert(name);
                    --round->pending;
                }
            }
            if (round->pending == 0) // every name was over a cap, or answered at once
                (*finished)();
        });
}

bool SourceService::hasPostTagInfo(const QString &id, TagAsker asker)
{
    const std::shared_ptr<Booru> b = usableFor(asker, id) ? booru(id) : nullptr;
    return b && b->client->profile().postTagInfo;
}

void SourceService::storePostTags(const QString &id, const Params &params, QObject *context,
                                  std::function<void(bool ok)> done, TagAsker asker)
{
    QObject *ctx = context ? context : this;
    const std::shared_ptr<Booru> b = usableFor(asker, id) ? booru(id) : nullptr;
    if (!b || !b->client->profile().postTagInfo) {
        QMetaObject::invokeMethod(ctx, [done] { done(false); }, Qt::QueuedConnection);
        return;
    }
    b->client->requestTagInfo(params, ctx, [this, id, ctx, done](UpstreamResult u) {
        if (!u.ok) {
            done(false);
            return;
        }
        const QList<gelbooru::Tag> tags = gelbooru::postTagInfo(u.json);
        if (tags.isEmpty()) {
            done(true);
            return;
        }
        backend().db().run([id, tags](QSqlDatabase &db) { storeTags(db, id, tags); }, ctx,
                           [done] { done(true); });
    });
}

void SourceService::finishPostTags(Booru::PostTags job, bool ok)
{
    for (const auto &[context, done] : job.waiters)
        if (context)
            QMetaObject::invokeMethod(context.data(), [done, ok] { done(ok); },
                                      Qt::QueuedConnection);
}

void SourceService::cachePostTags(const QString &postKey, const QStringList &names, bool ahead,
                                  QObject *context, std::function<void(bool ok)> done)
{
    QObject *ctx = context ? context : this;
    const core::PostKey key = core::PostKey::parse(postKey);
    if (key.id.isEmpty() || !hasPostTagInfo(key.booru)) {
        QMetaObject::invokeMethod(ctx, [done] { done(false); }, Qt::QueuedConnection);
        return;
    }
    // Asked only when a name is missing or stale in the cache.
    auto fresh = std::make_shared<int>(0);
    const qint64 since = QDateTime::currentMSecsSinceEpoch() - kTagTtlMs;
    backend().db().read(
        [booru = key.booru, names, since, fresh](QSqlDatabase &db) {
            if (names.isEmpty())
                return;
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select count(*) from source_tags where source = ? and "
                                     "fetched_at >= ? and name in (") +
                      placeholders(int(names.size())) + QLatin1Char(')'));
            q.addBindValue(booru);
            q.addBindValue(since);
            for (const QString &n : names)
                q.addBindValue(n);
            if (q.exec() && q.next())
                *fresh = q.value(0).toInt();
        },
        ctx,
        [this, key, names, ahead, ctx, fresh, done = std::move(done)]() mutable {
            const QSet<QString> unique(names.cbegin(), names.cend());
            if (*fresh >= unique.size()) {
                done(true);
                return;
            }
            const std::shared_ptr<Booru> b = usable(key.booru) ? booru(key.booru) : nullptr;
            if (!b) {
                done(false);
                return;
            }
            auto &queue = b->postTagQueue;
            auto same = std::find_if(queue.begin(), queue.end(),
                                     [&](const Booru::PostTags &j) { return j.id == key.id; });
            if (same == queue.end()) {
                queue.push_back({key.id, ahead, {}});
                same = std::prev(queue.end());
            } else if (!ahead) {
                // Asked for itself now: it moves up among the newest.
                Booru::PostTags job = std::move(*same);
                queue.erase(same);
                job.ahead = false;
                queue.push_back(std::move(job));
                same = std::prev(queue.end());
            }
            same->waiters.push_back({QPointer<QObject>(ctx), std::move(done)});
            while (queue.size() > size_t(kMaxWaitingPostTags)) {
                auto oldest = std::find_if(queue.begin(), queue.end(),
                                           [](const Booru::PostTags &j) { return j.ahead; });
                if (oldest == queue.end())
                    oldest = queue.begin();
                Booru::PostTags job = std::move(*oldest);
                queue.erase(oldest);
                finishPostTags(std::move(job), false);
            }
            sendPostTags(b);
        });
}

void SourceService::sendPostTags(const std::shared_ptr<Booru> &b)
{
    if (b->postTagsOut || b->dropped || b->postTagQueue.empty())
        return;
    auto &queue = b->postTagQueue;
    // The newest asked for itself, else the newest neighbour.
    auto next = std::find_if(queue.rbegin(), queue.rend(),
                             [](const Booru::PostTags &j) { return !j.ahead; });
    if (next == queue.rend())
        next = queue.rbegin();
    Booru::PostTags job = std::move(*next);
    queue.erase(std::next(next).base());
    b->postTagsOut = true;
    const QString id = b->client->profile().id;
    const QString postId = job.id;
    storePostTags(id, {{"s", "post"}, {"q", "index"}, {"id", postId}}, this,
                  [this, b, job = std::move(job)](bool ok) mutable {
                      b->postTagsOut = false;
                      finishPostTags(std::move(job), ok);
                      sendPostTags(b);
                  });
}

void SourceService::tagOn(const QString &id, const QString &name, QObject *context,
                          std::function<void(bool ok, std::optional<gelbooru::Tag>)> done,
                          InBackground background)
{
    if (!usable(id)) {
        done(false, std::nullopt);
        return;
    }
    const QPair<QString, QString> key{id, name};
    QObject *guard =
        m_tagOn.join(key, context ? context : this, std::move(done), std::move(background));
    if (!guard)
        return;
    const auto answer = [this, key, guard](const gelbooru::Tag &tag) {
        m_tagOn.finish(key, guard, true,
                       tag.category.isEmpty() ? std::nullopt : std::optional(tag));
    };
    // Only a row with a known count: one with -1 has Gelbooru's category, the tag may not exist.
    auto row = std::make_shared<std::optional<gelbooru::Tag>>();
    backend().db().read(
        [id, name, row](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select category, count from source_tags where source = ? "
                                     "and name = ? and count >= 0 and fetched_at >= ?"));
            q.addBindValue(id);
            q.addBindValue(name);
            q.addBindValue(QDateTime::currentMSecsSinceEpoch() - kTagTtlMs);
            if (q.exec() && q.next())
                *row = gelbooru::Tag{name, q.value(0).toString(), q.value(1).toLongLong()};
        },
        guard, [this, id, name, key, guard, row, answer] {
            if (*row) {
                answer(**row);
                return;
            }
            const std::shared_ptr<Booru> b = usable(id) ? booru(id) : nullptr;
            const auto asked = [this, id, name, key, guard, answer](UpstreamResult u) {
                if (!u.ok) {
                    m_tagOn.finish(key, guard, false, std::nullopt);
                    return;
                }
                const gelbooru::Tag tag = tagNamed(name, u.json);
                backend().db().run([id, tag](QSqlDatabase &db) { storeTags(db, id, {tag}); },
                                   guard, [answer, tag] { answer(tag); });
            };
            if (!b || !lookupTag(b, {name}, guard, asked,
                                 [this, key] { return m_tagOn.inBackground(key); }))
                m_tagOn.finish(key, guard, false, std::nullopt);
        });
}

void SourceService::tags(const QStringList &names, Reply reply)
{
    tagsOn(core::kGelbooru, names, std::move(reply));
}

void SourceService::tagsOn(const QString &id, const QStringList &names, Reply reply)
{
    if (!usable(id)) {
        reply(unavailable(id));
        return;
    }
    lookupTagsOn(id, names, this, [this, id, reply, name = booruName(id)](TagsResult r) {
        if (r.unavailable) {
            reply(unavailable(id));
            return;
        }
        if (!r.ok) {
            reply(failureFor(r.upstream, name));
            return;
        }
        QJsonArray tags;
        for (const gelbooru::Tag &t : r.tags)
            tags.append(tagJson(t));
        reply(Result::success(
            QJsonObject{{"tags", tags},
                        {"unanswered", QJsonArray::fromStringList(r.unanswered)}}));
    });
}

void SourceService::autocomplete(const QString &pattern, Reply reply)
{
    autocompleteOn(core::kGelbooru, pattern, std::move(reply));
}

namespace
{
/// `autocomplete.php` labels ("hatsune_miku (115182)") as tags with the category "unknown".
QList<gelbooru::Tag> labelTags(const QJsonValue &json, qsizetype limit)
{
    static const QRegularExpression label(QStringLiteral("^(.*) \\((\\d+)\\)$"));
    QList<gelbooru::Tag> out;
    for (const QJsonValue &v : json.toArray()) {
        const QJsonObject o = v.toObject();
        const QRegularExpressionMatch m = label.match(o.value(QStringLiteral("label")).toString());
        QString name = o.value(QStringLiteral("value")).toString();
        if (name.isEmpty() && m.hasMatch())
            name = m.captured(1);
        name = gelbooru::decodeEntities(name.trimmed());
        if (name.isEmpty())
            continue;
        const qint64 count = m.hasMatch() ? m.captured(2).toLongLong() : 0;
        out.push_back({name, QStringLiteral("unknown"), count});
        if (out.size() == limit)
            break;
    }
    return out;
}
} // namespace

void SourceService::tagCandidatesOn(
    const QString &id, const QString &prefix, QObject *context,
    std::function<void(bool ok, QStringList names, bool complete)> done, InBackground background)
{
    const std::shared_ptr<Booru> b = usable(id) ? booru(id) : nullptr;
    const bool gelbooru = id == core::kGelbooru;
    const auto answer = [done, gelbooru](UpstreamResult u) {
        if (!u.ok || (!gelbooru && !u.json.isArray())) {
            done(false, {}, false);
            return;
        }
        const qsizetype listed = u.json.toArray().size();
        QList<gelbooru::Tag> tags =
            gelbooru ? gelbooru::normalizeTags(u.json) : labelTags(u.json, listed);
        const bool complete =
            gelbooru ? tags.size() < kGelbooruCandidates : listed < kAutocompleteCandidates;
        std::stable_sort(
            tags.begin(), tags.end(),
            [](const gelbooru::Tag &a, const gelbooru::Tag &b) { return a.count > b.count; });
        QStringList names;
        for (const gelbooru::Tag &t : tags)
            names << t.name;
        done(true, names, complete);
    };
    if (!b || !lookupTag(b, {prefix, true}, context ? context : this, answer,
                         std::move(background)))
        done(false, {}, false);
}

void SourceService::autocompleteOn(const QString &id, const QString &pattern, Reply reply)
{
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    // In a safe workspace the suggestions go through the booru's TagSafety. A dropped booru's
    // TagSafety never answers: the guard does.
    auto send = [this, b, reply](const QList<gelbooru::Tag> &tags) {
        auto answer = [reply](const QList<gelbooru::Tag> &shown) {
            QJsonArray out;
            for (const gelbooru::Tag &t : shown)
                out.append(tagJson(t));
            reply(Result::success(QJsonObject{{"suggestions", out}}));
        };
        if (!backend().safeMode()) {
            answer(tags);
            return;
        }
        auto guard = std::make_shared<GuardedReply>();
        guard->reply = reply;
        guard->context = this;
        guard->fallback = Result::success(QJsonObject{{"suggestions", QJsonArray()}});
        b->tagSafety->filter(tags, this, [guard, answer](const QList<gelbooru::Tag> &shown) {
            guard->answered = true;
            answer(shown);
        });
    };
    if (id == core::kGelbooru) {
        b->client->request({{"s", "tag"},
                            {"q", "index"},
                            {"name_pattern", gelbooru::tagPrefix(pattern)},
                            {"orderby", "count"},
                            {"limit", "10"}},
                           this, [reply, send](UpstreamResult u) {
                               if (!u.ok) {
                                   reply(failureFor(u));
                                   return;
                               }
                               send(gelbooru::normalizeTags(u.json));
                           });
        return;
    }
    const QString name = b->client->profile().name;
    b->client->requestAutocomplete(pattern, this, [this, id, reply, send, name](UpstreamResult u) {
        if (!u.ok) {
            reply(failureFor(u, name));
            return;
        }
        const QList<gelbooru::Tag> tags = labelTags(u.json, kMaxSuggestions);
        if (tags.isEmpty()) {
            send(tags);
            return;
        }
        // Categories from the cache: this booru's, else Gelbooru's.
        auto categories = std::make_shared<QHash<QString, QString>>();
        QStringList names;
        for (const gelbooru::Tag &t : tags)
            names << t.name;
        backend().db().read(
            [id, names, categories](QSqlDatabase &db) {
                for (const QString &source : {id, core::kGelbooru}) {
                    QSqlQuery q(db);
                    q.prepare(QStringLiteral("select name, category from source_tags where "
                                             "source = ? and category <> '' and name in (") +
                              placeholders(int(names.size())) + QLatin1Char(')'));
                    q.addBindValue(source);
                    for (const QString &n : names)
                        q.addBindValue(n);
                    if (q.exec())
                        while (q.next())
                            if (!categories->contains(q.value(0).toString()))
                                categories->insert(q.value(0).toString(), q.value(1).toString());
                }
            },
            this, [tags, categories, send] {
                QList<gelbooru::Tag> out = tags;
                for (gelbooru::Tag &t : out)
                    t.category = categories->value(t.name, t.category);
                send(out);
            });
    });
}

} // namespace panbooru::backend
