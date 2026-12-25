#include "sourceservice.h"

#include "backend/jobs/jobservice.h"
#include "backend/log.h"
#include "backend/media/mediaref.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/notes/notesservice.h"
#include "backend/library/itemstore.h"
#include "backend/library/safesql.h"
#include "backend/library/sqlutil.h"
#include "backend/posthashes.h"
#include "backend/source/booruregistry.h"
#include "backend/source/boorusearch.h"
#include "backend/source/datewalk.h"
#include "core/blacklist.h"
#include "core/booruquery.h"
#include "core/exploresearch.h"
#include "core/postkey.h"
#include "core/posteddate.h"
#include "core/safemode.h"

#include <QDateTime>
#include <algorithm>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QSet>
#include <QSqlQuery>
#include <QRegularExpression>
#include <memory>

namespace panbooru::backend
{

namespace
{

QString placeholders(int n)
{
    QStringList p;
    for (int i = 0; i < n; ++i)
        p << QStringLiteral("?");
    return p.join(QLatin1Char(','));
}

QList<DatePost> parseDatePosts(const QJsonValue &json, const core::BooruProfile &profile)
{
    QList<DatePost> out;
    for (const gelbooru::Post &p : gelbooru::normalizePosts(json, profile)) {
        bool ok = false;
        const qint64 id = p.id.toLongLong(&ok);
        const QJsonValue at = p.json.value(QStringLiteral("postedAt"));
        if (ok && id > 0 && !at.isUndefined())
            out.push_back({id, qint64(at.toDouble())});
    }
    std::sort(out.begin(), out.end(), [](const DatePost &a, const DatePost &b) { return a.id < b.id; });
    return out;
}

std::optional<BooruRegistry::Entry> entryOf(Backend &backend, const QString &id)
{
    if (auto *registry = backend.service<BooruRegistry>())
        for (const BooruRegistry::Entry &e : registry->entries())
            if (e.profile.id == id)
                return e;
    return std::nullopt;
}

} // namespace

SourceService::SourceService(Backend &backend)
    : Service(backend), m_client(backend, this), m_tagSafety(backend, m_client, this),
      m_gelbooru(std::make_shared<Booru>()), m_tagMatcher(backend, *this)
{
    m_gelbooru->client = &m_client;
    m_gelbooru->tagSafety = &m_tagSafety;
    // The tag warm-up runs from startup on, whatever the workspace's safe mode is.
    m_tagSafety.setWarmupEnabled(true);
    if (!backend.fetcher())
        backend.setFetcher(std::make_unique<GelbooruFetcher>());
    if (auto *registry = backend.service<BooruRegistry>())
        connect(registry, &BooruRegistry::changed, this, &SourceService::boorusChanged);
}

void SourceService::start()
{
    if (auto *jobs = backend().service<JobService>()) {
        jobs->setTagCheckProvider([this]() -> QJsonValue {
            const auto p = m_tagSafety.warmupProgress();
            if (!p)
                return QJsonValue(QJsonValue::Null);
            return QJsonObject{{"checked", p->checked}, {"total", p->total}};
        });
        connect(&m_tagSafety, &TagSafety::warmupProgressChanged, this,
                [this] { emit backend().changed(QStringLiteral("tagCheck")); });
    }
}

GelbooruFetcher *SourceService::gelbooruFetcher() const
{
    return qobject_cast<GelbooruFetcher *>(backend().fetcher());
}

// ---- boorus -------------------------------------------------------------------------------

bool SourceService::requestable(const QString &id) const
{
    if (auto *registry = backend().service<BooruRegistry>())
        return registry->usable(id, false);
    return id == core::kGelbooru; // without a registry Gelbooru is on
}

void SourceService::drop(const std::shared_ptr<Booru> &b)
{
    b->dropped = true;
    UpstreamResult gone;
    gone.reason = UpstreamResult::Reason::Unavailable;
    while (!b->tagQueue.empty()) {
        const TagRequest request = b->tagQueue.front();
        b->tagQueue.pop_front();
        finishTagLookup(b, request, gone);
    }
    while (!b->postTagQueue.empty()) {
        Booru::PostTags job = std::move(b->postTagQueue.front());
        b->postTagQueue.pop_front();
        finishPostTags(std::move(job), false);
    }
}

std::shared_ptr<SourceService::Booru> SourceService::booru(const QString &id)
{
    if (!requestable(id))
        return nullptr;
    if (id == core::kGelbooru)
        return m_gelbooru;
    const std::optional<BooruRegistry::Entry> entry = entryOf(backend(), id);
    if (!entry)
        return nullptr;
    const auto it = m_boorus.constFind(id);
    if (it != m_boorus.constEnd()) {
        if ((*it)->client->profile() == entry->profile)
            return *it;
        const std::shared_ptr<Booru> old = *it;
        m_boorus.remove(id);
        drop(old);
    }
    auto b = std::make_shared<Booru>();
    b->ownClient = std::make_unique<GelbooruClient>(backend(), entry->profile);
    b->ownTagSafety = std::make_unique<TagSafety>(backend(), *b->ownClient);
    b->client = b->ownClient.get();
    b->tagSafety = b->ownTagSafety.get();
    m_boorus.insert(id, b);
    return b;
}

void SourceService::boorusChanged()
{
    QList<std::shared_ptr<Booru>> dropped;
    for (auto it = m_boorus.begin(); it != m_boorus.end();) {
        const std::optional<BooruRegistry::Entry> entry = entryOf(backend(), it.key());
        if (!requestable(it.key()) || !entry || entry->profile != (*it)->client->profile()) {
            dropped.append(*it);
            it = m_boorus.erase(it); // requests still out keep it alive until they answer
        } else {
            ++it;
        }
    }
    for (const std::shared_ptr<Booru> &b : dropped)
        drop(b);
}

GelbooruClient *SourceService::clientFor(const QString &id)
{
    const std::shared_ptr<Booru> b = booru(id);
    return b ? b->client : nullptr;
}

bool SourceService::usableFor(TagAsker asker, const QString &id) const
{
    return asker == TagAsker::Background ? requestable(id) : usable(id);
}

bool SourceService::usable(const QString &id) const
{
    const bool safe = backend().safeMode();
    if (auto *registry = backend().service<BooruRegistry>())
        return registry->usable(id, safe);
    return id == core::kGelbooru;
}

QString SourceService::booruName(const QString &id) const
{
    if (id == core::kGelbooru)
        return core::gelbooruProfile().name;
    const std::optional<BooruRegistry::Entry> entry = entryOf(backend(), id);
    return entry ? entry->profile.name : id;
}

namespace
{
QString gelbooruOnlyWhenSafe()
{
    return QStringLiteral("Safe workspaces search Gelbooru only");
}
} // namespace

QString SourceService::unusableReason(const QString &id, bool safe) const
{
    auto *registry = backend().service<BooruRegistry>();
    if (!registry)
        return id == core::kGelbooru ? QString() : id + QStringLiteral(" was removed");
    if (registry->usable(id, safe))
        return {};
    const std::optional<BooruRegistry::Entry> entry = entryOf(backend(), id);
    if (!entry)
        return id + QStringLiteral(" was removed");
    const QString name = entry->profile.name;
    if (!entry->enabled)
        return name + QStringLiteral(" is switched off");
    if (safe && id != core::kGelbooru)
        return gelbooruOnlyWhenSafe();
    return name + QStringLiteral(" needs its user id and API key");
}

Result SourceService::unavailable(const QString &id) const
{
    if (backend().safeMode() && id != core::kGelbooru)
        return Result::error("BOORU_UNAVAILABLE", gelbooruOnlyWhenSafe());
    return Result::error("BOORU_UNAVAILABLE", booruName(id) + QStringLiteral(" isn't available"));
}

Result SourceService::failureFor(const UpstreamResult &u, const QString &name)
{
    using Reason = UpstreamResult::Reason;
    switch (u.reason) {
    case Reason::Auth:
        return Result::error("SOURCE_AUTH_REQUIRED",
                             name + QStringLiteral(" rejected the request"));
    case Reason::RateLimited: {
        Result r = Result::error(
            "RATE_LIMITED", name + QStringLiteral(" is rate limiting requests. Try again shortly."),
            true);
        r.extra.insert(QStringLiteral("retryAfterMs"), double(u.retryAfterMs));
        return r;
    }
    case Reason::Unavailable:
        return Result::error("UPSTREAM_UNAVAILABLE", name + QStringLiteral(" could not be reached"),
                             true);
    case Reason::Credentials:
        return Result::error("SOURCE_AUTH_REQUIRED",
                             QStringLiteral("The saved %1 credentials could not be read. Open "
                                            "Settings to allow keychain access or validate them "
                                            "again.")
                                 .arg(name));
    default:
        return Result::error("UPSTREAM_INVALID",
                             name + QStringLiteral(" returned an unreadable response"));
    }
}

namespace
{
/// The md5 in lower case, or "" when it is not 32 hex digits.
QString validMd5(const QString &md5)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{32}$"));
    return hex.match(md5).hasMatch() ? md5.toLower() : QString();
}
} // namespace

void SourceService::annotate(const QString &booru, const QList<gelbooru::Post> &posts,
                             std::function<void(QJsonArray)> done)
{
    QList<library::PostRef> refs;
    QStringList keys; // by post
    for (const auto &p : posts) {
        const QString key = core::PostKey{booru, p.id}.toString();
        keys << key;
        backend().postHashes().remember(key, p.md5);
        if (!key.isEmpty() && !p.fileUrl.isEmpty())
            refs.append({key, p.md5});
    }
    auto saved = std::make_shared<QHash<QString, QString>>(); // post key -> item id
    // Saved items whose snapshot has no preview URL (saved before it was recorded).
    auto noPreview = std::make_shared<QSet<QString>>();
    // Keys whose item is that very post (not the same file from another booru): only those take
    // this page's preview URL into their snapshot.
    auto ownItem = std::make_shared<QSet<QString>>();
    // In a safe workspace: keys whose file is saved, from this or another booru, under a rating
    // other than General. The media layer would refuse that item, and a post any copy of which
    // fails safe mode is left out.
    auto unsafeCopy = std::make_shared<QSet<QString>>();
    const bool safe = backend().safeMode();
    Backend *be = &backend();
    RatingRegistry *ratings = &backend().ratings();
    RemoteMedia *remote = &backend().remoteMedia();
    NotesService *notes = backend().service<NotesService>(); // Thread-safe; lives with Backend.
    auto finish = [booru, posts, keys, saved, noPreview, ownItem, unsafeCopy, safe, ratings, remote,
                   notes, be, done = std::move(done)] {
        QJsonArray out;
        QList<std::pair<QString, QString>> backfill; // item id, preview URL
        QList<std::pair<QString, RemoteMedia::ItemUrls>> copies; // item id, this post's URLs
        for (qsizetype i = 0; i < posts.size(); ++i) {
            const gelbooru::Post &p = posts.at(i);
            const QString &key = keys.at(i);
            QJsonObject o = p.json;
            o.insert(QStringLiteral("id"), key);
            if (const QString md5 = validMd5(p.md5); !md5.isEmpty())
                o.insert(QStringLiteral("md5"), md5);
            const QString rating = o.value(QStringLiteral("rating")).toString();
            ratings->rememberPost(key, rating);
            if (notes && o.value(QStringLiteral("hasNotes")).isBool())
                notes->rememberHasNotes(key, o.value(QStringLiteral("hasNotes")).toBool());
            if (!p.fileUrl.isEmpty())
                ratings->rememberRef(remote->rememberPost(key, p.fileUrl), rating);
            for (const QUrl &url : {p.previewUrl, p.sampleUrl})
                if (!url.isEmpty())
                    ratings->rememberRef(remote->remember(url), rating);
            // Backstop to the rewritten query: a safe workspace never receives other posts.
            if (safe && (!core::isSafeRating(rating) || unsafeCopy->contains(key)))
                continue;
            QString ref;
            const auto it = saved->constFind(key);
            if (it != saved->constEnd()) {
                ref = MediaRef::item(*it);
                ratings->rememberRef(ref, rating); // counts once the item is purged
                o.insert(QStringLiteral("mediaRef"), ref);
                o.insert(QStringLiteral("previewRef"), ref);
                o.insert(QStringLiteral("sampleRef"), ref);
                // Once the item is purged, the post is shown and saved from its own booru.
                if (!ownItem->contains(key))
                    copies.append({*it, {QString::fromLatin1(p.fileUrl.toEncoded()),
                                         QString::fromLatin1(p.previewUrl.toEncoded())}});
                if (noPreview->contains(*it) && !p.previewUrl.isEmpty() &&
                    p.previewUrl != p.fileUrl) {
                    // The item can't make a video poster without it: use this page's preview and,
                    // when the item is this post's, record it so the library has it from now on.
                    o.insert(QStringLiteral("previewRef"), MediaRef::remote(p.previewUrl));
                    if (ownItem->contains(key))
                        backfill.append({*it, QString::fromLatin1(p.previewUrl.toEncoded())});
                }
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
        if ((!backfill.isEmpty() || !copies.isEmpty()) && !be->inMaintenance())
            be->db().run([backfill, copies, booru](QSqlDatabase &conn) {
                library::Transaction tx(conn);
                for (const auto &[itemId, previewUrl] : backfill)
                    library::addMissingPreviewUrl(conn, itemId, previewUrl);
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                for (const auto &[itemId, urls] : copies)
                    RemoteMedia::rememberItem(conn, itemId, booru, urls, now);
                tx.commit();
            });
        done(out);
    };
    if (refs.isEmpty()) {
        finish();
        return;
    }
    backend().db().read(
        [refs, saved, noPreview, ownItem, unsafeCopy, safe](QSqlDatabase &db) {
            // That post's item, else the same file saved from another booru.
            *saved = library::itemsForPosts(db, refs);
            if (saved->isEmpty())
                return;
            const QStringList items(saved->cbegin(), saved->cend());
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select si.id, si.source, si.remote_id, ps.snapshot from "
                                     "saved_items si left join post_snapshots ps on "
                                     "ps.id = si.snapshot_id where si.id in (") +
                      placeholders(int(items.size())) + QLatin1Char(')'));
            for (const QString &id : items)
                q.addBindValue(id);
            QHash<QString, QString> keyOfItem;
            if (q.exec())
                while (q.next()) {
                    const QString itemId = q.value(0).toString();
                    keyOfItem.insert(itemId, core::PostKey{q.value(1).toString(),
                                                           q.value(2).toString()}
                                                 .toString());
                    const QJsonObject snap =
                        QJsonDocument::fromJson(q.value(3).toString().toUtf8()).object();
                    if (!snap.isEmpty() && !snap.contains(QLatin1String("previewUrl")))
                        noPreview->insert(itemId);
                }
            for (auto it = saved->cbegin(); it != saved->cend(); ++it)
                if (keyOfItem.value(*it) == it.key())
                    ownItem->insert(it.key());
            if (!safe)
                return;
            const QSet<QString> safeItems = library::safeItemIds(db, items);
            for (auto it = saved->cbegin(); it != saved->cend(); ++it)
                if (!safeItems.contains(*it))
                    unsafeCopy->insert(it.key());
        },
        this, finish);
}

void SourceService::search(const QString &query, const QStringList &ratings, qint64 page,
                           Reply reply)
{
    searchWith(query, ratings, page, std::nullopt, std::move(reply));
}

std::optional<QString> SourceService::frozenSearchTags(const QString &query, const QStringList &ratings,
                                                      const core::BlacklistList &blacklist, bool safe)
{
    const std::optional<QString> base = boorusearch::searchTags(query, ratings, safe);
    if (!base)
        return std::nullopt;
    // The blacklist goes upstream after the safe-mode rewrite (the rewrite is repeated inside
    // searchBlacklistTerms so the "Blacklist on" tooltip computes the same terms).
    const core::UpstreamTerms excluded = core::searchBlacklistTerms(query, ratings, blacklist, safe);
    if (excluded.terms.isEmpty())
        return *base;
    return (*base + QLatin1Char(' ') + excluded.terms.join(QLatin1Char(' '))).trimmed();
}

void SourceService::searchWith(const QString &query, const QStringList &ratings, qint64 page,
                               const std::optional<core::BlacklistList> &blacklist, Reply reply)
{
    searchOn(core::kGelbooru, query, ratings, page, blacklist, std::move(reply));
}

void SourceService::searchOn(const QString &id, const QString &query, const QStringList &ratings,
                             qint64 page, const std::optional<core::BlacklistList> &blacklist,
                             Reply reply)
{
    searchPosts(id, query, ratings, page, blacklist ? *blacklist : backend().blacklist(), {},
                std::move(reply));
}

void SourceService::searchPosts(const QString &id, const QString &query, const QStringList &ratings,
                                qint64 pageArg, const core::BlacklistList &list,
                                const boorusearch::MatchedBlacklist &matched, Reply reply)
{
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    const qint64 page = qMax<qint64>(0, pageArg);
    const bool safe = backend().safeMode();
    const auto params = [page](const QString &tags) {
        return Params{{"s", "post"}, {"q", "index"}, {"tags", tags}, {"limit", "20"},
                      {"pid", QString::number(page)}};
    };

    if (id == core::kGelbooru) {
        std::optional<QString> frozen = frozenSearchTags(query, ratings, list, safe);
        if (!frozen) {
            reply(Result::success(QJsonObject{{"posts", QJsonArray()}, {"total", 0}}));
            return;
        }
        for (const QString &tag : matched.sent)
            *frozen += QStringLiteral(" -") + tag;
        b->client->request(params(frozen->trimmed()), this, [this, reply](UpstreamResult u) {
            if (!u.ok) {
                reply(failureFor(u));
                return;
            }
            const QList<gelbooru::Post> page = gelbooru::normalizePosts(u.json);
            const auto total = gelbooru::totalCount(u.json);
            // A safe workspace may leave posts out: the page's own size says whether it was full.
            annotate(core::kGelbooru, page,
                     [reply, total, fetched = page.size()](QJsonArray posts) {
                         QJsonObject data{{"posts", posts}, {"fetched", qint64(fetched)}};
                         if (total)
                             data.insert(QStringLiteral("total"), *total);
                         reply(Result::success(data));
                     });
        });
        return;
    }

    const core::BooruProfile profile = b->client->profile();
    const boorusearch::BooruSearch plan =
        boorusearch::booruSearch(query, ratings, list, safe, profile, matched);
    if (plan.kind == boorusearch::BooruSearch::Kind::Nothing) {
        reply(Result::success(QJsonObject{{"posts", QJsonArray()}, {"total", 0}}));
        return;
    }
    if (plan.kind == boorusearch::BooruSearch::Kind::Unsupported) {
        reply(Result::error("BOORU_UNSUPPORTED",
                            profile.name + QStringLiteral(" can't run this search")));
        return;
    }
    b->client->request(params(plan.tags), this, [this, plan, profile, reply](UpstreamResult u) {
        if (!u.ok) {
            reply(failureFor(u, profile.name));
            return;
        }
        // The site's index can lag behind its posts: check what the query asked for again.
        const QList<gelbooru::Post> page = gelbooru::normalizePosts(u.json, profile);
        const QList<gelbooru::Post> kept = boorusearch::requestedPosts(plan, page);
        const auto total = gelbooru::totalCount(u.json);
        const qsizetype fetched = page.size();
        // The md5 of every post the check removed: a merged feed leaves out its other copies.
        QSet<QString> keptIds;
        for (const gelbooru::Post &p : kept)
            keptIds.insert(p.id);
        QJsonArray dropped;
        for (const gelbooru::Post &p : page)
            if (!keptIds.contains(p.id))
                if (const QString md5 = validMd5(p.md5); !md5.isEmpty())
                    dropped.append(md5);
        annotate(profile.id, kept, [reply, total, fetched, dropped](QJsonArray posts) {
            QJsonObject data{{"posts", posts}, {"fetched", qint64(fetched)}, {"dropped", dropped}};
            if (total)
                data.insert(QStringLiteral("total"), *total);
            reply(Result::success(data));
        });
    });
}

// ---- searches with matched tags ----------------------------------------------------------

struct SourceService::MatchedSearch {
    QString booru, query; ///< the query as typed
    QStringList ratings;
    qint64 page = 0;
    core::BlacklistList blacklist; ///< as typed
    Reply reply;
    std::function<bool()> wanted;
    TagMatcher::Matches blacklistMatches; ///< of the blacklist's tags, the known ones
    QStringList unknownBlacklist;         ///< its tags to look up: without one, or an old one

    bool abandoned() const { return wanted && !wanted(); }
};

namespace
{

/// `query` with the tags of `matches` replaced. One with broken syntax stays as it is: the search
/// answers for it as `searchOn` does.
core::MatchedQuery matchedQuery(const QString &query, const TagMatcher::Matches &matches)
{
    core::MatchedQuery out = core::applyTagMatches(query, matches);
    if (out.kind == core::MatchedQuery::Kind::Broken)
        out = {core::MatchedQuery::Kind::Ok, query, {}, {}};
    return out;
}

/// `tagsUsed` of a reply. A tag that was not looked up is listed as itself.
QHash<QString, QString> tagsUsed(const QString &query, const core::MatchedQuery &tags)
{
    QHash<QString, QString> used = tags.used;
    for (const QString &name : core::matchableTags(query))
        if (!used.contains(name))
            used.insert(name, name);
    return used;
}

QJsonObject namesJson(const QHash<QString, QString> &names)
{
    QJsonObject out;
    for (auto it = names.cbegin(); it != names.cend(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

} // namespace

void SourceService::searchMatchedOn(const QString &id, const QString &query,
                                    const QStringList &ratings, qint64 page,
                                    const std::optional<core::BlacklistList> &blacklist,
                                    Reply reply, const QJsonObject &matched,
                                    std::function<bool()> wanted)
{
    if (!usable(id)) {
        reply(unavailable(id));
        return;
    }
    auto search = std::make_shared<MatchedSearch>();
    search->booru = id;
    search->query = query;
    search->ratings = ratings;
    search->page = page;
    search->blacklist = blacklist ? *blacklist : backend().blacklist();
    search->reply = std::move(reply);
    search->wanted = std::move(wanted);
    const auto send = [this, search](const core::MatchedQuery &tags) {
        sendMatched(search, tags, [this, search, tags](const Result &r) {
            answerMatched(search, tags, r);
        });
    };

    if (!matched.isEmpty()) {
        core::MatchedQuery tags;
        tags.query = matched.value(QStringLiteral("query")).toString();
        const QJsonObject used = matched.value(QStringLiteral("used")).toObject();
        for (auto it = used.begin(); it != used.end(); ++it)
            tags.used.insert(it.key(), it.value().toString());
        const QJsonObject names = matched.value(QStringLiteral("blacklist")).toObject();
        for (auto it = names.begin(); it != names.end(); ++it) {
            // Only the name counts from here on: "" is a tag the booru doesn't have.
            core::TagMatch match;
            match.name = it.value().toString();
            search->blacklistMatches.insert(it.key(), match);
        }
        send(tags);
        return;
    }

    const QStringList names = core::matchableTags(query);
    QStringList blacklistNames;
    for (const QString &tag : search->blacklist.tags)
        if (core::matchableTags(tag) == QStringList{tag})
            blacklistNames.append(tag);
    m_tagMatcher.cached(
        id, names + blacklistNames, this,
        [this, search, names, blacklistNames, send](const TagMatcher::Matches &known,
                                                    const QStringList &,
                                                    const TagMatcher::Matches &stale) {
            if (search->abandoned())
                return;
            for (const QString &tag : blacklistNames) {
                // Nothing waits for these, so a match past its age goes on hiding posts until the
                // lookup after this search replaces it.
                if (const auto old = stale.constFind(tag); old != stale.constEnd()) {
                    search->blacklistMatches.insert(tag, *old);
                    search->unknownBlacklist.append(tag);
                } else if (const auto it = known.constFind(tag); it != known.constEnd()) {
                    search->blacklistMatches.insert(tag, *it);
                } else {
                    search->unknownBlacklist.append(tag);
                }
            }
            QStringList unknown;
            for (const QString &name : names)
                if (!known.contains(name))
                    unknown.append(name);
            const core::MatchedQuery tags = matchedQuery(search->query, known);
            if (tags.kind == core::MatchedQuery::Kind::MissingRequired)
                answerMissing(search, tags); // whatever the unknown ones turn out to be
            else if (unknown.isEmpty())
                send(tags);
            else
                searchWhileMatching(search, tags, known, unknown);
        });
}

void SourceService::sendMatched(const MatchedSearchPtr &search, const core::MatchedQuery &tags,
                                Reply reply)
{
    const boorusearch::MatchedBlacklist blacklist = boorusearch::matchedBlacklist(
        search->blacklist.tags, search->query, tags.query, search->blacklistMatches);
    const QStringList hidden = blacklist.sent + blacklist.typed;
    if (usable(search->booru) && core::everyPostHas(tags.query, {hidden.cbegin(), hidden.cend()})) {
        reply(Result::success(QJsonObject{{"posts", QJsonArray()}, {"total", 0}, {"fetched", 0}}));
        return;
    }
    searchPosts(search->booru, tags.query, search->ratings, search->page,
                {{}, search->blacklist.ratings}, blacklist, std::move(reply));
}

void SourceService::searchWhileMatching(const MatchedSearchPtr &search,
                                        const core::MatchedQuery &typed,
                                        const TagMatcher::Matches &known,
                                        const QStringList &unknown)
{
    struct Both {
        std::optional<Result> held;
        std::optional<TagMatcher::Matches> matches;
    };
    auto both = std::make_shared<Both>();
    const auto arrived = [this, search, typed, both] {
        if (!both->held || !both->matches || search->abandoned())
            return;
        const core::MatchedQuery tags = matchedQuery(search->query, *both->matches);
        if (tags.kind == core::MatchedQuery::Kind::MissingRequired) {
            answerMissing(search, tags);
        } else if (tags.query == typed.query) {
            answerMatched(search, tags, *both->held);
        } else {
            sendMatched(search, tags, [this, search, tags](const Result &r) {
                answerMatched(search, tags, r);
            });
        }
    };
    sendMatched(search, typed, [both, arrived](const Result &r) {
        both->held = r;
        arrived();
    });
    // A name that could not be looked up is absent from the matches: it stays as typed.
    m_tagMatcher.resolve(search->booru, unknown, this,
                         [both, arrived, known](bool, TagMatcher::Matches found) {
                             found.insert(known);
                             both->matches = found;
                             arrived();
                         });
}

void SourceService::answerMatched(const MatchedSearchPtr &search, const core::MatchedQuery &tags,
                                  Result result)
{
    if (result.ok) {
        const QJsonObject used = namesJson(tagsUsed(search->query, tags));
        QHash<QString, QString> blacklist;
        for (auto it = search->blacklistMatches.cbegin(); it != search->blacklistMatches.cend();
             ++it)
            blacklist.insert(it.key(), it->name);
        QJsonObject data = result.data.toObject();
        data.insert(QStringLiteral("tagsUsed"), used);
        data.insert(QStringLiteral("matched"), QJsonObject{{"query", tags.query},
                                                           {"used", used},
                                                           {"blacklist", namesJson(blacklist)}});
        result.data = data;
        m_tagMatcher.resolveInBackground(search->booru, search->unknownBlacklist);
    }
    search->reply(result);
}

void SourceService::answerMissing(const MatchedSearchPtr &search, const core::MatchedQuery &tags)
{
    Result r = Result::error("BOORU_MISSING_TAG",
                             booruName(search->booru) + QStringLiteral(" has no tag ") +
                                 tags.missing.join(QStringLiteral(", ")));
    r.extra.insert(QStringLiteral("missing"), QJsonArray::fromStringList(tags.missing));
    r.extra.insert(QStringLiteral("tagsUsed"), namesJson(tagsUsed(search->query, tags)));
    search->reply(r);
}

void SourceService::count(const QString &query, const QStringList &ratings, Reply reply)
{
    countOn(core::kGelbooru, query, ratings, std::move(reply));
}

void SourceService::countOn(const QString &id, const QString &query, const QStringList &ratings,
                            Reply reply)
{
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    const core::BooruProfile &profile = b->client->profile();
    std::optional<QString> tags =
        boorusearch::searchTags(query,
                                id == core::kGelbooru ? ratings
                                                      : boorusearch::normalizedRatings(ratings),
                                backend().safeMode());
    if (!tags) {
        reply(Result::success(QJsonObject{{"total", 0}}));
        return;
    }
    if (id != core::kGelbooru) {
        tags = core::translateQuery(*tags, profile);
        if (!tags) {
            reply(Result::error("BOORU_UNSUPPORTED",
                                profile.name + QStringLiteral(" can't run this search")));
            return;
        }
    }
    b->client->request({{"s", "post"}, {"q", "index"}, {"tags", *tags}, {"limit", "1"},
                        {"pid", "0"}},
                       this, [reply, name = profile.name](UpstreamResult u) {
                           if (!u.ok) {
                               reply(failureFor(u, name));
                               return;
                           }
                           reply(Result::success(QJsonObject{
                               {"total", double(gelbooru::totalCount(u.json).value_or(0))}}));
                       });
}

void SourceService::fetchPost(const QString &id, QObject *context,
                              std::function<void(PostResult)> done)
{
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    const core::PostKey key = core::PostKey::parse(id);
    if (!digits.match(key.id).hasMatch()) {
        PostResult r;
        r.status = PostResult::Status::NotFound;
        done(r);
        return;
    }
    const std::shared_ptr<Booru> b = booru(key.booru);
    if (!b) {
        PostResult r;
        r.upstream.reason = UpstreamResult::Reason::Unavailable;
        done(r);
        return;
    }
    b->client->request({{"s", "post"}, {"q", "index"}, {"id", key.id}}, context,
                       [b, done = std::move(done)](UpstreamResult u) {
                           PostResult r;
                           r.upstream = u;
                           if (u.ok) {
                               const auto posts =
                                   gelbooru::normalizePosts(u.json, b->client->profile());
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

void SourceService::postById(const QString &id, Reply reply)
{
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    const core::PostKey key = core::PostKey::parse(id);
    if (!digits.match(key.id).hasMatch()) {
        reply(Result::badRequest(QStringLiteral("Post id is invalid")));
        return;
    }
    if (!usable(key.booru)) {
        reply(unavailable(key.booru));
        return;
    }
    fetchPost(id, this, [this, key, reply](PostResult r) {
        if (r.status == PostResult::Status::NotFound) {
            reply(Result::notFound(QStringLiteral("Post was not found")));
            return;
        }
        if (r.status == PostResult::Status::Failed) {
            reply(failureFor(r.upstream, booruName(key.booru)));
            return;
        }
        annotate(key.booru, {r.post}, [reply](QJsonArray posts) {
            if (posts.isEmpty()) { // not General, in a safe workspace
                reply(Result::notFound(QStringLiteral("Post was not found")));
                return;
            }
            reply(Result::success(QJsonObject{{"post", posts.first()}}));
        });
    });
}

void SourceService::dateBounds(const QString &from, const QString &to, const QString &timeZone,
                               Reply reply)
{
    dateBoundsOn(core::kGelbooru, from, to, timeZone, std::move(reply));
}

void SourceService::dateBoundsOn(const QString &id, const QString &from, const QString &to,
                                 const QString &timeZone, Reply reply)
{
    const QString tz = core::validTimeZone(timeZone);
    if ((!from.isEmpty() && !core::isCivilDate(from)) || (!to.isEmpty() && !core::isCivilDate(to)) ||
        core::rangeInverted(from, to)) {
        reply(Result::badRequest(QStringLiteral("Posted dates are invalid or out of order")));
        return;
    }
    const std::shared_ptr<Booru> b = booru(id);
    if (!b || !usable(id)) {
        reply(unavailable(id));
        return;
    }
    if (from.isEmpty() && to.isEmpty()) {
        reply(Result::success(QJsonObject()));
        return;
    }
    const core::BooruProfile profile = b->client->profile();
    // The walk's tags as the booru reads them.
    const auto walkTags = [profile](std::optional<qint64> minId) -> std::optional<QString> {
        const QString tags = minId ? QStringLiteral("id:>=%1 sort:id:asc").arg(*minId)
                                   : QStringLiteral("sort:id:desc");
        return profile.id == core::kGelbooru ? std::optional<QString>(tags)
                                             : core::translateQuery(tags, profile);
    };
    if (!walkTags(std::nullopt) || !walkTags(1)) {
        reply(Result::error("BOORU_UNSUPPORTED",
                            profile.name + QStringLiteral(" can't run this search")));
        return;
    }

    std::shared_ptr<Dates> &dates = m_dates[id];
    if (!dates)
        dates = std::make_shared<Dates>();
    auto failure = std::make_shared<UpstreamResult>();
    auto stopped = std::make_shared<bool>(false); // the booru was dropped during the walk
    DateWalkDeps deps;
    deps.resolved = &dates->resolved;
    deps.newest = &dates->newest;
    deps.newestAt = &dates->newestAt;
    deps.fetchPosts = [this, id, b, profile, walkTags, failure, stopped](
                          std::optional<qint64> minId, int limit,
                          std::function<void(bool, QList<DatePost>)> cb) {
        const std::optional<QString> tags = walkTags(minId);
        if (b->dropped || booru(id) != b || !tags) {
            // Dropped or switched off meanwhile: stop before asking again.
            *stopped = *stopped || tags.has_value();
            if (failure->reason == UpstreamResult::Reason::None)
                failure->reason = tags ? UpstreamResult::Reason::Unavailable
                                       : UpstreamResult::Reason::Invalid;
            QMetaObject::invokeMethod(
                this, [cb = std::move(cb)] { cb(false, {}); }, Qt::QueuedConnection);
            return;
        }
        b->client->request({{"s", "post"}, {"q", "index"}, {"tags", *tags},
                            {"limit", QString::number(limit)}},
                           this, [failure, profile, cb = std::move(cb)](UpstreamResult u) {
                               if (!u.ok && failure->reason == UpstreamResult::Reason::None)
                                   *failure = u;
                               cb(u.ok, u.ok ? parseDatePosts(u.json, profile) : QList<DatePost>());
                           });
    };
    deps.loadSamples = [this, id](
                           qint64 instant,
                           std::function<void(std::optional<DatePost>, std::optional<DatePost>)> cb) {
        auto before = std::make_shared<std::optional<DatePost>>();
        auto after = std::make_shared<std::optional<DatePost>>();
        // Stays on the writer: it must see samples `putSamples` queued just before, or the date
        // search asks upstream again.
        backend().db().run(
            [id, instant, before, after](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare(QStringLiteral(
                    "select id, posted_at from posted_id_samples where source = ? and "
                    "posted_at < ? order by posted_at desc, id desc limit 1"));
                q.addBindValue(id);
                q.addBindValue(instant);
                if (q.exec() && q.next())
                    *before = DatePost{q.value(0).toLongLong(), q.value(1).toLongLong()};
                QSqlQuery q2(db);
                q2.prepare(QStringLiteral(
                    "select id, posted_at from posted_id_samples where source = ? and "
                    "posted_at >= ? order by posted_at asc, id asc limit 1"));
                q2.addBindValue(id);
                q2.addBindValue(instant);
                if (q2.exec() && q2.next())
                    *after = DatePost{q2.value(0).toLongLong(), q2.value(1).toLongLong()};
            },
            this, [before, after, cb = std::move(cb)] { cb(*before, *after); });
    };
    deps.putSamples = [this, id](const QList<DatePost> &posts) {
        backend().db().run([id, posts](QSqlDatabase &db) {
            db.transaction();
            QSqlQuery q(db);
            q.prepare(QStringLiteral("insert or ignore into posted_id_samples (source, id, "
                                     "posted_at) values (?, ?, ?)"));
            for (const DatePost &p : posts) {
                q.addBindValue(id);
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
    auto complete = [this, id, pending, failure, stopped, reply, name = profile.name,
                     hasFrom = !from.isEmpty(), hasTo = !to.isEmpty()]() {
        if (--pending->remaining > 0)
            return;
        using Status = InstantResult::Status;
        auto bad = [&](const std::optional<InstantResult> &r) {
            return r && (r->status == Status::Upstream || r->status == Status::Exhausted);
        };
        if (bad(pending->from) || bad(pending->to)) {
            if (*stopped)
                reply(unavailable(id));
            else if (failure->reason == UpstreamResult::Reason::RateLimited ||
                     failure->reason == UpstreamResult::Reason::Unavailable)
                reply(failureFor(*failure, name));
            else
                reply(Result::error("UPSTREAM_INVALID",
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

void SourceService::status(Reply reply)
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

} // namespace panbooru::backend
