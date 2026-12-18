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

QString placeholders(int n)
{
    QStringList p;
    for (int i = 0; i < n; ++i)
        p << QStringLiteral("?");
    return p.join(QLatin1Char(','));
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

bool SourceService::lookupTag(const std::shared_ptr<Booru> &b, const QString &name,
                              QObject *context, std::function<void(UpstreamResult)> done)
{
    const auto it = b->tagLookups.find(name);
    if (it != b->tagLookups.end()) {
        it->append({context, std::move(done)});
        return true;
    }
    const bool now = b->tagRequests < kMaxTagRequests;
    if (!now && b->tagQueue.size() >= size_t(kMaxQueuedTags))
        return false;
    b->tagLookups.insert(name, {TagWaiter{context, std::move(done)}});
    if (now)
        sendTagLookup(b, name);
    else
        b->tagQueue.push_back(name);
    return true;
}

void SourceService::sendTagLookup(const std::shared_ptr<Booru> &b, const QString &name)
{
    ++b->tagRequests;
    // Sent on this service, whatever the callers' contexts: the queue must always move on.
    b->client->request({{"s", "tag"}, {"q", "index"}, {"name", name}}, this,
                       [this, b, name](UpstreamResult u) {
                           --b->tagRequests;
                           finishTagLookup(b, name, u);
                           while (b->tagRequests < kMaxTagRequests && !b->tagQueue.empty()) {
                               const QString next = b->tagQueue.front();
                               b->tagQueue.pop_front();
                               const QList<TagWaiter> &waiters = b->tagLookups[next];
                               const bool wanted =
                                   std::any_of(waiters.cbegin(), waiters.cend(),
                                               [](const TagWaiter &w) { return !w.context.isNull(); });
                               if (!wanted) // every caller is gone: nothing to ask
                                   b->tagLookups.remove(next);
                               else
                                   sendTagLookup(b, next);
                           }
                       });
}

void SourceService::finishTagLookup(const std::shared_ptr<Booru> &b, const QString &name,
                                    const UpstreamResult &u)
{
    for (const TagWaiter &w : b->tagLookups.take(name))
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
                                 std::function<void(TagsResult)> done)
{
    // A booru that can't be asked (off, removed, no key, not in a safe workspace) still serves its
    // cache: file-name templates and the library tag refresh keep their categories.
    const bool canAsk = usable(id);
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
                UpstreamResult failure;
                bool failed = false;
                bool finished = false; ///< answers can arrive synchronously (no fetcher)
            };
            auto round = std::make_shared<Round>();
            round->fresh = reused;
            const std::shared_ptr<Booru> b = booru(id);
            auto finished = std::make_shared<std::function<void()>>();
            *finished = [this, id, round, present, done, context]() {
                if (round->finished)
                    return;
                round->finished = true;
                TagsResult r;
                r.tags = present(round->fresh, round->capped);
                r.ok = !round->failed || !r.tags.isEmpty();
                r.upstream = round->failure;
                if (round->fresh.isEmpty()) {
                    done(r);
                    return;
                }
                const QList<gelbooru::Tag> toStore = round->fresh.values();
                backend().db().run(
                    [id, toStore](QSqlDatabase &db) {
                        const qint64 at = QDateTime::currentMSecsSinceEpoch();
                        db.transaction();
                        QSqlQuery q(db);
                        q.prepare(QStringLiteral(
                            "insert into source_tags (source, name, category, count, fetched_at) "
                            "values (?, ?, ?, ?, ?) on conflict (source, name) do update "
                            "set category = excluded.category, count = excluded.count, "
                            "fetched_at = excluded.fetched_at"));
                        for (const gelbooru::Tag &t : toStore) {
                            q.addBindValue(id);
                            q.addBindValue(t.name);
                            q.addBindValue(t.category);
                            q.addBindValue(t.count);
                            q.addBindValue(at);
                            q.exec();
                        }
                        db.commit();
                    },
                    context ? context : this, [r, done] { done(r); });
            };
            const auto failed = [round](const UpstreamResult &u) {
                if (!round->failed) {
                    round->failed = true;
                    round->failure = u;
                }
            };
            if (refresh.isEmpty() || !b) {
                if (!refresh.isEmpty()) {
                    UpstreamResult u;
                    u.reason = UpstreamResult::Reason::Unavailable;
                    failed(u);
                }
                (*finished)();
                return;
            }
            if (gelbooru) {
                const qsizetype chunks = (refresh.size() + kTagChunk - 1) / kTagChunk;
                round->pending = int(chunks);
                for (qsizetype i = 0; i < refresh.size(); i += kTagChunk) {
                    const QString joined = refresh.mid(i, kTagChunk).join(QLatin1Char(' '));
                    b->client->request({{"s", "tag"}, {"q", "index"}, {"names", joined}},
                                       context ? context : this,
                                       [round, finished, failed](UpstreamResult u) {
                                           if (u.ok) {
                                               for (const gelbooru::Tag &t :
                                                    gelbooru::normalizeTags(u.json))
                                                   if (!t.name.isEmpty())
                                                       round->fresh.insert(t.name, t);
                                           } else {
                                               failed(u);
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
                        // A miss unless found; "" rather than null: the column is not null.
                        gelbooru::Tag found{name, QStringLiteral(""), 0};
                        for (const gelbooru::Tag &t : gelbooru::normalizeTags(u.json))
                            if (t.name == name && !t.category.isEmpty())
                                found = t;
                        round->fresh.insert(name, found);
                    } else {
                        failed(u);
                    }
                    if (--round->pending == 0)
                        (*finished)();
                };
                if (i >= kMaxTagNamesPerCall || !lookupTag(b, name, ctx, answer)) {
                    round->capped.insert(name);
                    --round->pending;
                }
            }
            if (round->pending == 0) // every name was over a cap, or answered at once
                (*finished)();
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
        reply(Result::success(QJsonObject{{"tags", tags}}));
    });
}

void SourceService::autocomplete(const QString &pattern, Reply reply)
{
    autocompleteOn(core::kGelbooru, pattern, std::move(reply));
}

namespace
{
/// `autocomplete.php` labels ("hatsune_miku (115182)") as tags with the category "unknown".
QList<gelbooru::Tag> labelTags(const QJsonValue &json)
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
        if (out.size() == kMaxSuggestions)
            break;
    }
    return out;
}
} // namespace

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
        const QList<gelbooru::Tag> tags = labelTags(u.json);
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
