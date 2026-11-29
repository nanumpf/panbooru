#include "sourceservice.h"

#include "backend/log.h"
#include "backend/media/mediaref.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/datewalk.h"
#include "core/posteddate.h"
#include "core/safemode.h"

#include <QDateTime>
#include <algorithm>
#include <QJsonArray>
#include <QSqlQuery>
#include <QRegularExpression>
#include <memory>

namespace panbooru::backend
{

namespace
{

constexpr qint64 kTagTtlMs = 24 * 60 * 60 * 1000;
constexpr int kTagChunk = 100;
constexpr int kMaxCredentialUserId = 64;
constexpr int kMaxCredentialApiKey = 256;

QString bodyString(const QJsonValue &body, const QString &key)
{
    const QJsonValue v = body.isObject() ? body.toObject().value(key) : QJsonValue();
    return v.isString() ? v.toString() : QString();
}

QStringList stringList(const QJsonValue &v)
{
    QStringList out;
    if (v.isArray())
        for (const QJsonValue &item : v.toArray())
            if (item.isString())
                out << item.toString();
    return out;
}

QString placeholders(int n)
{
    QStringList p;
    for (int i = 0; i < n; ++i)
        p << QStringLiteral("?");
    return p.join(QLatin1Char(','));
}

QList<DatePost> parseDatePosts(const QJsonValue &json)
{
    QList<DatePost> out;
    for (const gelbooru::Post &p : gelbooru::normalizePosts(json)) {
        bool ok = false;
        const qint64 id = p.id.toLongLong(&ok);
        const QJsonValue at = p.json.value(QStringLiteral("postedAt"));
        if (ok && id > 0 && !at.isUndefined())
            out.push_back({id, qint64(at.toDouble())});
    }
    std::sort(out.begin(), out.end(), [](const DatePost &a, const DatePost &b) { return a.id < b.id; });
    return out;
}

} // namespace

SourceService::SourceService(Backend &backend) : Service(backend), m_client(backend, this)
{
    if (!backend.fetcher())
        backend.setFetcher(std::make_unique<GelbooruFetcher>());
}

GelbooruFetcher *SourceService::gelbooruFetcher() const
{
    return qobject_cast<GelbooruFetcher *>(backend().fetcher());
}

void SourceService::registerRoutes(Router &router)
{
    auto bind = [this](void (SourceService::*fn)(const Request &, Reply)) {
        return [this, fn](const Request &req, Reply reply) { (this->*fn)(req, std::move(reply)); };
    };
    router.add("POST", "/api/source/gelbooru/search", bind(&SourceService::search));
    router.add("POST", "/api/source/gelbooru/date-bounds", bind(&SourceService::dateBounds));
    router.add("POST", "/api/source/gelbooru/tags", bind(&SourceService::tags));
    router.add("POST", "/api/source/gelbooru/autocomplete", bind(&SourceService::autocomplete));
    router.add("GET", "/api/source/gelbooru/posts/:id", bind(&SourceService::postById));
    router.add("GET", "/api/source/gelbooru/status", bind(&SourceService::status));
    router.add("GET", "/api/settings/gelbooru", bind(&SourceService::getSettings));
    router.add("POST", "/api/settings/gelbooru", bind(&SourceService::saveSettings));
    router.add("DELETE", "/api/settings/gelbooru", bind(&SourceService::clearSettings));
    router.add("POST", "/api/settings/gelbooru/validate", bind(&SourceService::validateSettings));
}

Result SourceService::failureFor(const UpstreamResult &u)
{
    using Reason = UpstreamResult::Reason;
    switch (u.reason) {
    case Reason::Auth:
        return Result::failure(502, "SOURCE_AUTH_REQUIRED", "Gelbooru rejected the request");
    case Reason::RateLimited: {
        Result r = Result::failure(429, "RATE_LIMITED",
                                   "Gelbooru is rate limiting requests. Try again shortly.", true);
        r.extra.insert(QStringLiteral("retryAfterMs"), double(u.retryAfterMs));
        return r;
    }
    case Reason::Unavailable:
        return Result::failure(502, "UPSTREAM_UNAVAILABLE", "Gelbooru could not be reached", true);
    case Reason::Credentials:
        return Result::failure(502, "SOURCE_AUTH_REQUIRED",
                               "The saved Gelbooru credentials could not be read. Open Settings to "
                               "allow keychain access or validate them again.");
    default:
        return Result::failure(502, "UPSTREAM_INVALID", "Gelbooru returned an unreadable response");
    }
}

void SourceService::annotate(const QList<gelbooru::Post> &posts,
                             std::function<void(QJsonArray)> done)
{
    QStringList ids;
    for (const auto &p : posts)
        if (!p.id.isEmpty() && !p.fileUrl.isEmpty())
            ids << p.id;
    auto saved = std::make_shared<QHash<QString, QString>>();
    const bool safe = backend().safeMode();
    RatingRegistry *ratings = &backend().ratings();
    auto finish = [posts, saved, safe, ratings, done = std::move(done)] {
        QJsonArray out;
        for (const gelbooru::Post &p : posts) {
            QJsonObject o = p.json;
            const QString rating = o.value(QStringLiteral("rating")).toString();
            ratings->rememberPost(p.id, rating);
            for (const QUrl &url : {p.fileUrl, p.previewUrl, p.sampleUrl})
                if (!url.isEmpty())
                    ratings->rememberRef(MediaRef::remote(url), rating);
            // Backstop to the rewritten query: a safe workspace never receives other posts.
            if (safe && !core::isSafeRating(rating))
                continue;
            QString ref;
            const auto it = saved->constFind(p.id);
            if (it != saved->constEnd()) {
                ref = MediaRef::item(*it);
                o.insert(QStringLiteral("mediaRef"), ref);
                o.insert(QStringLiteral("previewRef"), ref);
                o.insert(QStringLiteral("sampleRef"), ref);
            } else if (!p.fileUrl.isEmpty()) {
                o.insert(QStringLiteral("mediaRef"), MediaRef::remote(p.fileUrl));
                if (!p.previewUrl.isEmpty())
                    o.insert(QStringLiteral("previewRef"), MediaRef::remote(p.previewUrl));
                if (!p.sampleUrl.isEmpty())
                    o.insert(QStringLiteral("sampleRef"), MediaRef::remote(p.sampleUrl));
            } else {
                o.insert(QStringLiteral("mediaRef"), QString());
            }
            out.append(o);
        }
        done(out);
    };
    if (ids.isEmpty()) {
        finish();
        return;
    }
    backend().db().run(
        [ids, saved](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select remote_id, id from saved_items where source = "
                                     "'gelbooru' and remote_id in (") +
                      placeholders(int(ids.size())) + QLatin1Char(')'));
            for (const QString &id : ids)
                q.addBindValue(id);
            if (q.exec())
                while (q.next())
                    saved->insert(q.value(0).toString(), q.value(1).toString());
        },
        this, finish);
}

void SourceService::search(const Request &request, Reply reply)
{
    const QString query = bodyString(request.body, QStringLiteral("query"));
    const QStringList ratings =
        stringList(request.body.isObject() ? request.body.toObject().value("ratings")
                                           : QJsonValue());
    const QJsonValue pageValue = request.body.isObject() ? request.body.toObject().value("page")
                                                         : QJsonValue();
    qint64 page = 0;
    if (pageValue.isDouble() && pageValue.toDouble() >= 0 &&
        pageValue.toDouble() == double(qint64(pageValue.toDouble())))
        page = qint64(pageValue.toDouble());
    QString effectiveQuery = query;
    QStringList effectiveRatings = ratings;
    if (backend().safeMode()) {
        // Safe workspace: the view's rating filter intersected with General, and no rating terms
        // of the query's own (docs/SAFE-MODE-PLAN.md section 5).
        effectiveQuery = core::stripRatingTerms(query);
        effectiveRatings = core::safeRatings(ratings);
        if (effectiveRatings.isEmpty()) {
            reply(Result::success(QJsonObject{{"posts", QJsonArray()}, {"total", 0}}));
            return;
        }
    }
    const QString ratingText = gelbooru::compileRatingTags(effectiveRatings);
    const QString tags = ratingText.isEmpty()
                             ? effectiveQuery
                             : (effectiveQuery + QLatin1Char(' ') + ratingText).trimmed();

    m_client.request({{"s", "post"}, {"q", "index"}, {"tags", tags}, {"limit", "20"},
                      {"pid", QString::number(page)}},
                     this, [this, reply](UpstreamResult u) {
                         if (!u.ok) {
                             reply(failureFor(u));
                             return;
                         }
                         const auto total = gelbooru::totalCount(u.json);
                         annotate(gelbooru::normalizePosts(u.json), [reply, total](QJsonArray posts) {
                             QJsonObject data{{"posts", posts}};
                             if (total)
                                 data.insert(QStringLiteral("total"), *total);
                             reply(Result::success(data));
                         });
                     });
}

void SourceService::fetchPost(const QString &id, QObject *context,
                              std::function<void(PostResult)> done)
{
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    if (!digits.match(id).hasMatch()) {
        PostResult r;
        r.status = PostResult::Status::NotFound;
        done(r);
        return;
    }
    m_client.request({{"s", "post"}, {"q", "index"}, {"id", id}}, context,
                     [done = std::move(done)](UpstreamResult u) {
                         PostResult r;
                         r.upstream = u;
                         if (u.ok) {
                             const auto posts = gelbooru::normalizePosts(u.json);
                             if (posts.isEmpty()) {
                                 r.status = PostResult::Status::NotFound;
                             } else {
                                 r.status = PostResult::Status::Ok;
                                 r.post = posts.first();
                             }
                         }
                         done(r);
                     });
}

void SourceService::postById(const Request &request, Reply reply)
{
    const QString id = request.params.value("id").toString();
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    if (!digits.match(id).hasMatch()) {
        reply(Result::badRequest(QStringLiteral("Post id is invalid")));
        return;
    }
    fetchPost(id, this, [this, reply](PostResult r) {
        if (r.status == PostResult::Status::NotFound) {
            reply(Result::notFound(QStringLiteral("Post was not found")));
            return;
        }
        if (r.status == PostResult::Status::Failed) {
            reply(failureFor(r.upstream));
            return;
        }
        annotate({r.post}, [reply](QJsonArray posts) {
            if (posts.isEmpty()) { // not General, in a safe workspace
                reply(Result::notFound(QStringLiteral("Post was not found")));
                return;
            }
            reply(Result::success(QJsonObject{{"post", posts.first()}}));
        });
    });
}

void SourceService::lookupTags(const QStringList &names, QObject *context,
                               std::function<void(TagsResult)> done)
{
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
        QString category;
        qint64 count = 0;
        qint64 fetchedAt = 0;
    };
    auto cached = std::make_shared<QHash<QString, Cached>>();
    backend().db().run(
        [unique, cached](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select name, category, count, fetched_at from source_tags "
                                     "where source = 'gelbooru' and name in (") +
                      placeholders(int(unique.size())) + QLatin1Char(')'));
            for (const QString &n : unique)
                q.addBindValue(n);
            if (q.exec())
                while (q.next())
                    cached->insert(q.value(0).toString(), {q.value(1).toString(),
                                                           q.value(2).toLongLong(),
                                                           q.value(3).toLongLong()});
        },
        context ? context : this,
        [this, unique, cached, context, done = std::move(done)]() mutable {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            QStringList refresh;
            for (const QString &n : unique) {
                const auto it = cached->constFind(n);
                if (it == cached->constEnd() || now - it->fetchedAt > kTagTtlMs)
                    refresh << n;
            }
            auto present = [unique, cached](const QHash<QString, gelbooru::Tag> &fresh) {
                QList<gelbooru::Tag> out;
                for (const QString &n : unique) {
                    if (fresh.contains(n))
                        out.append(fresh.value(n));
                    else if (cached->contains(n))
                        out.push_back({n, cached->value(n).category, cached->value(n).count});
                }
                return out;
            };
            if (refresh.isEmpty()) {
                TagsResult r;
                r.ok = true;
                r.tags = present({});
                done(r);
                return;
            }
            struct Round {
                int pending = 0;
                QHash<QString, gelbooru::Tag> fresh;
                UpstreamResult failure;
                bool failed = false;
            };
            auto round = std::make_shared<Round>();
            const qsizetype chunks = (refresh.size() + kTagChunk - 1) / kTagChunk;
            round->pending = int(chunks);
            auto finished = std::make_shared<std::function<void()>>();
            *finished = [this, round, present, done, context]() {
                TagsResult r;
                r.tags = present(round->fresh);
                r.ok = !round->failed || !r.tags.isEmpty();
                r.upstream = round->failure;
                if (round->fresh.isEmpty()) {
                    done(r);
                    return;
                }
                const QList<gelbooru::Tag> toStore = round->fresh.values();
                backend().db().run(
                    [toStore](QSqlDatabase &db) {
                        const qint64 at = QDateTime::currentMSecsSinceEpoch();
                        db.transaction();
                        QSqlQuery q(db);
                        q.prepare(QStringLiteral(
                            "insert into source_tags (source, name, category, count, fetched_at) "
                            "values ('gelbooru', ?, ?, ?, ?) on conflict (source, name) do update "
                            "set category = excluded.category, count = excluded.count, "
                            "fetched_at = excluded.fetched_at"));
                        for (const gelbooru::Tag &t : toStore) {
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
            for (qsizetype i = 0; i < refresh.size(); i += kTagChunk) {
                const QString joined = refresh.mid(i, kTagChunk).join(QLatin1Char(' '));
                m_client.request({{"s", "tag"}, {"q", "index"}, {"names", joined}},
                                 context ? context : this,
                                 [round, finished](UpstreamResult u) {
                                     if (u.ok) {
                                         for (const gelbooru::Tag &t : gelbooru::normalizeTags(u.json))
                                             if (!t.name.isEmpty())
                                                 round->fresh.insert(t.name, t);
                                     } else if (!round->failed) {
                                         round->failed = true;
                                         round->failure = u;
                                     }
                                     if (--round->pending == 0)
                                         (*finished)();
                                 });
            }
        });
}

void SourceService::tags(const Request &request, Reply reply)
{
    const QStringList names = stringList(
        request.body.isObject() ? request.body.toObject().value("names") : QJsonValue());
    lookupTags(names, this, [reply](TagsResult r) {
        if (!r.ok) {
            reply(failureFor(r.upstream));
            return;
        }
        QJsonArray tags;
        for (const gelbooru::Tag &t : r.tags)
            tags.append(QJsonObject{{"name", t.name}, {"category", t.category}, {"count", t.count}});
        reply(Result::success(QJsonObject{{"tags", tags}}));
    });
}

void SourceService::autocomplete(const Request &request, Reply reply)
{
    const QString pattern = bodyString(request.body, QStringLiteral("pattern"));
    m_client.request({{"s", "tag"}, {"q", "index"}, {"name_pattern", gelbooru::tagPrefix(pattern)},
                      {"orderby", "count"}, {"limit", "10"}},
                     this, [reply](UpstreamResult u) {
                         if (!u.ok) {
                             reply(failureFor(u));
                             return;
                         }
                         QJsonArray out;
                         for (const gelbooru::Tag &t : gelbooru::normalizeTags(u.json))
                             out.append(QJsonObject{
                                 {"name", t.name}, {"category", t.category}, {"count", t.count}});
                         reply(Result::success(QJsonObject{{"suggestions", out}}));
                     });
}

void SourceService::dateBounds(const Request &request, Reply reply)
{
    const QString from = bodyString(request.body, QStringLiteral("from"));
    const QString to = bodyString(request.body, QStringLiteral("to"));
    const QString tz = core::validTimeZone(bodyString(request.body, QStringLiteral("timeZone")));
    if ((!from.isEmpty() && !core::isCivilDate(from)) || (!to.isEmpty() && !core::isCivilDate(to)) ||
        core::rangeInverted(from, to)) {
        reply(Result::badRequest(QStringLiteral("Posted dates are invalid or out of order")));
        return;
    }
    if (from.isEmpty() && to.isEmpty()) {
        reply(Result::success(QJsonObject()));
        return;
    }

    auto failure = std::make_shared<UpstreamResult>();
    DateWalkDeps deps;
    deps.resolved = &m_resolved;
    deps.newest = &m_newest;
    deps.newestAt = &m_newestAt;
    deps.fetchPosts = [this, failure](std::optional<qint64> minId, int limit,
                                      std::function<void(bool, QList<DatePost>)> cb) {
        const QString tags = minId ? QStringLiteral("id:>=%1 sort:id:asc").arg(*minId)
                                   : QStringLiteral("sort:id:desc");
        m_client.request({{"s", "post"}, {"q", "index"}, {"tags", tags},
                          {"limit", QString::number(limit)}},
                         this, [failure, cb = std::move(cb)](UpstreamResult u) {
                             if (!u.ok && failure->reason == UpstreamResult::Reason::None)
                                 *failure = u;
                             cb(u.ok, u.ok ? parseDatePosts(u.json) : QList<DatePost>());
                         });
    };
    deps.loadSamples = [this](qint64 instant,
                              std::function<void(std::optional<DatePost>, std::optional<DatePost>)> cb) {
        auto before = std::make_shared<std::optional<DatePost>>();
        auto after = std::make_shared<std::optional<DatePost>>();
        backend().db().run(
            [instant, before, after](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare(QStringLiteral(
                    "select id, posted_at from posted_id_samples where source = 'gelbooru' and "
                    "posted_at < ? order by posted_at desc, id desc limit 1"));
                q.addBindValue(instant);
                if (q.exec() && q.next())
                    *before = DatePost{q.value(0).toLongLong(), q.value(1).toLongLong()};
                QSqlQuery q2(db);
                q2.prepare(QStringLiteral(
                    "select id, posted_at from posted_id_samples where source = 'gelbooru' and "
                    "posted_at >= ? order by posted_at asc, id asc limit 1"));
                q2.addBindValue(instant);
                if (q2.exec() && q2.next())
                    *after = DatePost{q2.value(0).toLongLong(), q2.value(1).toLongLong()};
            },
            this, [before, after, cb = std::move(cb)] { cb(*before, *after); });
    };
    deps.putSamples = [this](const QList<DatePost> &posts) {
        backend().db().run([posts](QSqlDatabase &db) {
            db.transaction();
            QSqlQuery q(db);
            q.prepare(QStringLiteral("insert or ignore into posted_id_samples (source, id, "
                                     "posted_at) values ('gelbooru', ?, ?)"));
            for (const DatePost &p : posts) {
                q.addBindValue(p.id);
                q.addBindValue(p.postedAt);
                q.exec();
            }
            db.commit();
        });
    };

    struct Pending {
        int remaining = 0;
        std::optional<InstantResult> from;
        std::optional<InstantResult> to;
    };
    auto pending = std::make_shared<Pending>();
    pending->remaining = (from.isEmpty() ? 0 : 1) + (to.isEmpty() ? 0 : 1);
    auto complete = [this, pending, failure, reply, hasFrom = !from.isEmpty(),
                     hasTo = !to.isEmpty()]() {
        if (--pending->remaining > 0)
            return;
        using Status = InstantResult::Status;
        auto bad = [&](const std::optional<InstantResult> &r) {
            return r && (r->status == Status::Upstream || r->status == Status::Exhausted);
        };
        if (bad(pending->from) || bad(pending->to)) {
            if (failure->reason == UpstreamResult::Reason::RateLimited ||
                failure->reason == UpstreamResult::Reason::Unavailable)
                reply(failureFor(*failure));
            else
                reply(Result::failure(502, "UPSTREAM_INVALID",
                                      "The posted date could not be resolved. Try again."));
            return;
        }
        QJsonObject data;
        if (hasFrom) {
            const InstantResult &r = *pending->from;
            data.insert(QStringLiteral("fromId"),
                        r.status == Status::Found ? r.id : r.newest + 1);
        }
        if (hasTo && pending->to->status == Status::Found)
            data.insert(QStringLiteral("toId"), pending->to->id);
        reply(Result::success(data));
    };
    // Both bounds walk at once: the wait is network latency, not work.
    if (!from.isEmpty()) {
        (new DateWalk(core::zonedDayStartMs(from, tz), deps,
                      [pending, complete](InstantResult r) {
                          pending->from = r;
                          complete();
                      }, this))
            ->start();
    }
    if (!to.isEmpty()) {
        (new DateWalk(core::zonedDayStartMs(to, tz, true), deps,
                      [pending, complete](InstantResult r) {
                          pending->to = r;
                          complete();
                      }, this))
            ->start();
    }
}

void SourceService::status(const Request &, Reply reply)
{
    QJsonObject o{{"limited", false}, {"retryAfterMs", 0}, {"consecutiveFailures", 0}};
    if (GelbooruFetcher *f = gelbooruFetcher()) {
        const auto api = f->rateLimit(FetchKind::Api);
        const auto media = f->rateLimit(FetchKind::Media);
        o = QJsonObject{{"limited", api.limited || media.limited},
                        {"retryAfterMs", double(qMax(api.retryAfterMs, media.retryAfterMs))},
                        {"consecutiveFailures", qMax(api.consecutiveFailures, media.consecutiveFailures)},
                        {"api", QJsonObject{{"limited", api.limited},
                                            {"retryAfterMs", double(api.retryAfterMs)}}},
                        {"media", QJsonObject{{"limited", media.limited},
                                              {"retryAfterMs", double(media.retryAfterMs)}}}};
    }
    reply(Result::success(o));
}

// ---- settings ---------------------------------------------------------------------------

namespace
{
bool credentialsReadable(SecretStore &s)
{
    return s.readable(gelbooru_keys::userId) && s.readable(gelbooru_keys::apiKey);
}
} // namespace

QJsonObject SourceService::settingsJson() const
{
    if (!credentialsReadable(backend().secrets()))
        return QJsonObject{{"configured", false}, {"validated", false}, {"unavailable", true}};
    const Credentials c = m_client.storedCredentials();
    if (!c.isComplete())
        return QJsonObject{{"configured", false}, {"validated", false}};
    const bool validated = backend().secrets().get(gelbooru_keys::validated) == QLatin1String("1");
    return QJsonObject{{"configured", true}, {"validated", validated}, {"userId", c.userId}};
}

void SourceService::getSettings(const Request &, Reply reply)
{
    // Opening Settings retries a keychain read that was denied or cancelled (it may prompt).
    backend().secrets().retryUnreadable();
    reply(Result::success(settingsJson()));
}

namespace
{
bool credentialsValid(const QString &userId, const QString &apiKey)
{
    return !userId.isEmpty() && !apiKey.isEmpty() && userId.size() <= kMaxCredentialUserId &&
           apiKey.size() <= kMaxCredentialApiKey;
}
} // namespace

namespace
{
/// Writes both values or neither: a failed second write restores the first, so the source never
/// pairs a new user id with an old key (or the reverse).
bool replaceCredentials(SecretStore &s, const Credentials &next)
{
    const Credentials previous{s.get(gelbooru_keys::userId), s.get(gelbooru_keys::apiKey)};
    if (!s.set(gelbooru_keys::userId, next.userId))
        return false;
    if (s.set(gelbooru_keys::apiKey, next.apiKey))
        return true;
    if (previous.userId.isEmpty())
        s.remove(gelbooru_keys::userId);
    else
        s.set(gelbooru_keys::userId, previous.userId);
    return false;
}
} // namespace

void SourceService::saveSettings(const Request &request, Reply reply)
{
    const QString userId = bodyString(request.body, QStringLiteral("userId")).trimmed();
    const QString apiKey = bodyString(request.body, QStringLiteral("apiKey")).trimmed();
    if (!credentialsValid(userId, apiKey)) {
        reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
        return;
    }
    // Unvalidated store (legacy route, tests). The app UI only uses .../validate.
    SecretStore &s = backend().secrets();
    if (!replaceCredentials(s, Credentials{userId, apiKey}) ||
        !s.set(gelbooru_keys::validated, QStringLiteral("0"))) {
        reply(Result::failure(500, "SECRET_UNAVAILABLE", "Credentials could not be stored"));
        return;
    }
    reply(Result::success(settingsJson()));
}

void SourceService::clearSettings(const Request &, Reply reply)
{
    SecretStore &s = backend().secrets();
    s.remove(gelbooru_keys::userId);
    s.remove(gelbooru_keys::apiKey);
    s.remove(gelbooru_keys::validated);
    reply(Result::success(settingsJson()));
}


void SourceService::validateSettings(const Request &request, Reply reply)
{
    QString userId = bodyString(request.body, QStringLiteral("userId")).trimmed();
    QString apiKey = bodyString(request.body, QStringLiteral("apiKey")).trimmed();
    const bool explicitCredentials = !userId.isEmpty() || !apiKey.isEmpty();
    if (explicitCredentials) {
        if (!credentialsValid(userId, apiKey)) {
            reply(Result::badRequest(QStringLiteral("Credentials are invalid")));
            return;
        }
    } else {
        if (!credentialsReadable(backend().secrets())) {
            backend().secrets().retryUnreadable();
            reply(Result::failure(503, "SECRET_UNAVAILABLE",
                                  "The saved credentials could not be read from the keychain"));
            return;
        }
        const Credentials stored = m_client.storedCredentials();
        if (!stored.isComplete()) {
            reply(Result::badRequest(QStringLiteral("No credentials are saved")));
            return;
        }
        userId = stored.userId;
        apiKey = stored.apiKey;
    }
    const Credentials probe{userId, apiKey};
    m_client.request({{"s", "post"}, {"q", "index"}, {"limit", "1"}}, this,
                     [this, reply, probe, explicitCredentials](UpstreamResult u) {
                         // A 200 with a JSON `success: false` body is how the API says "bad key".
                         bool rejected = u.reason == UpstreamResult::Reason::Auth ||
                                         u.reason == UpstreamResult::Reason::Invalid;
                         if (u.ok && u.json.isObject()) {
                             const QJsonObject o = u.json.toObject();
                             rejected = o.value("success").isBool() && !o.value("success").toBool();
                         }
                         SecretStore &s = backend().secrets();
                         if (u.ok && !rejected) {
                             if (explicitCredentials && !replaceCredentials(s, probe)) {
                                 reply(Result::failure(500, "SECRET_UNAVAILABLE",
                                                       "Credentials could not be stored. The "
                                                       "saved ones are still in use"));
                                 return;
                             }
                             s.set(gelbooru_keys::validated, QStringLiteral("1"));
                             reply(Result::success(settingsJson()));
                             return;
                         }
                         if (!explicitCredentials)
                             s.set(gelbooru_keys::validated, QStringLiteral("0"));
                         if (rejected)
                             reply(Result::failure(502, "SOURCE_AUTH_REQUIRED",
                                                   "Gelbooru rejected the credentials"));
                         else
                             reply(failureFor(u));
                     },
                     &probe);
}

} // namespace panbooru::backend
