#include "multifeed.h"

#include "core/postkey.h"
#include "sourcecontroller.h"

#include <algorithm>

using namespace panbooru::core;

MultiFeed::MultiFeed(SourceController *source, const Config &config, QObject *parent)
    : QObject(parent), m_source(source), m_config(config),
      m_merge(config.boorus, feedOrder(config.query, config.filters.sort))
{
    for (const QString &id : config.boorus) {
        Booru booru;
        booru.id = id;
        booru.filters = filtersOnBooru(config.filters, id);
        booru.windowKnown = !booru.filters.dated() || booru.filters.resolved();
        m_boorus.push_back(std::move(booru));
    }
    seed(config.shown);
    m_config.shown.clear();
    m_waitTimer.setSingleShot(true);
    m_waitTimer.setInterval(kFirstScreenWaitMs);
    connect(&m_waitTimer, &QTimer::timeout, this, [this] {
        m_merge.deadlinePassed();
        advance();
    });
    m_askTimer.setSingleShot(true);
    connect(&m_askTimer, &QTimer::timeout, this, &MultiFeed::advance);
    if (m_source)
        connect(m_source, &SourceController::searchFinished, this, &MultiFeed::onSearchFinished);
}

MultiFeed::~MultiFeed()
{
    cancel();
}

void MultiFeed::seed(const QVariantList &shown)
{
    QList<FeedTile> tiles;
    QHash<QString, QString> md5ByKey;
    QHash<QString, int> shownOf;
    for (const QVariant &value : shown) {
        const QVariantMap post = value.toMap();
        FeedTile tile;
        tile.key = post.value("id").toString();
        tile.actKey = post.value("actId", tile.key).toString();
        for (const QVariant &copy : post.value("copies").toList())
            tile.copies.append(copy.toMap().value("id").toString());
        if (tile.copies.isEmpty())
            tile.copies.append(tile.actKey);
        md5ByKey.insert(tile.key, post.value("md5").toString());
        m_posts.insert(tile.actKey, post);
        ++shownOf[PostKey::parse(tile.key).booru];
        tiles.append(tile);
    }
    m_merge.seed(tiles, md5ByKey);
    m_anyPlaced = !tiles.isEmpty();
    for (Booru &booru : m_boorus)
        booru.page = shownOf.value(booru.id) / explorePageSize;
}

void MultiFeed::start()
{
    more();
}

void MultiFeed::more()
{
    if (m_cancelled || m_demand > 0 || ended())
        return;
    m_demand = kScreenPosts;
    advance();
}

void MultiFeed::retry(const QString &id)
{
    Booru *booru = find(id);
    if (m_cancelled || !booru || m_merge.state(id) != FeedMerge::State::Failed)
        return;
    // Nobody asks an ended feed for more posts: the retry does.
    if (ended() && m_demand <= 0)
        m_demand = kScreenPosts;
    booru->code.clear();
    booru->message.clear();
    booru->answered = false;
    if (booru->matched.isEmpty())
        booru->tagsUsed.clear(); // the matches are read again
    m_allFailed = false;
    m_merge.retry(id);
    advance();
}

void MultiFeed::cancel()
{
    m_cancelled = true;
    m_waitTimer.stop();
    m_askTimer.stop();
    for (Booru &booru : m_boorus) {
        if (booru.token && m_source)
            m_source->cancel(booru.token);
        booru.token = 0;
    }
}

QVariantList MultiFeed::booruStates() const
{
    QVariantList out;
    for (const Booru &booru : m_boorus) {
        const FeedMerge::State merged = m_merge.state(booru.id);
        const QString state = merged == FeedMerge::State::Failed      ? QStringLiteral("failed")
                              : merged == FeedMerge::State::Exhausted ? QStringLiteral("ended")
                              : booru.answered                        ? QStringLiteral("ok")
                                                                      : QStringLiteral("loading");
        out.append(QVariantMap{
            {"id", booru.id}, {"state", state}, {"code", booru.code}, {"count", booru.count}});
    }
    return out;
}

MultiFeed::TagUse MultiFeed::tagUse(const QString &id, const QString &tag) const
{
    if (id == m_config.defaultBooru)
        return {TagUse::State::Same, tag};
    const Booru *booru = find(id);
    if (!booru || !booru->tagsUsed.contains(tag))
        return {};
    const QString used = booru->tagsUsed.value(tag).toString();
    if (used.isEmpty())
        return {TagUse::State::Missing, {}};
    return {used == tag ? TagUse::State::Same : TagUse::State::Translated, used};
}

QString MultiFeed::failureMessage() const
{
    return m_boorus.empty() ? QString() : m_boorus.front().message;
}

const MultiFeed::Booru *MultiFeed::find(const QString &id) const
{
    const auto it = std::find_if(m_boorus.begin(), m_boorus.end(),
                                 [&](const Booru &b) { return b.id == id; });
    return it == m_boorus.end() ? nullptr : &*it;
}

MultiFeed::Booru *MultiFeed::find(const QString &id)
{
    return const_cast<Booru *>(std::as_const(*this).find(id));
}

// ---- the loop -------------------------------------------------------------------------------

void MultiFeed::advance()
{
    if (m_advancing) {
        m_again = true;
        return;
    }
    const QPointer<MultiFeed> self(this);
    m_advancing = true;
    do {
        m_again = false;
        round();
        if (!self)
            return;
    } while (m_again && !m_cancelled);
    m_advancing = false;
}

void MultiFeed::round()
{
    if (m_cancelled)
        return;
    const FeedMerge::Step step = m_merge.take(m_demand);
    if (!step.placed.isEmpty()) {
        m_demand -= int(step.placed.size());
        m_anyPlaced = true;
        m_waitTimer.stop(); // the next wait is a new one
    }
    if (m_demand <= 0 || !m_merge.blocked())
        m_waitTimer.stop();
    else if (!m_waitTimer.isActive())
        m_waitTimer.start();
    ask();
    learn(step.placed);
    learn(step.updated);

    // A slot may cancel or delete the feed.
    const QPointer<MultiFeed> self(this);
    const auto gone = [&self] { return !self || self->m_cancelled; };
    if (!step.placed.isEmpty())
        emit placed(tilePosts(step.placed));
    if (gone())
        return;
    if (!step.updated.isEmpty())
        emit updated(tilePosts(step.updated));
    if (gone())
        return;
    const Reported now{booruStates(), firstScreenDone(), ended(), placing()};
    if (now != m_reported) {
        m_reported = now;
        emit changed();
    }
    if (gone() || m_allFailed || !allFailed())
        return;
    m_allFailed = true;
    emit failedAll(m_boorus.front().code);
}

// ---- requests -------------------------------------------------------------------------------

void MultiFeed::ask()
{
    qint64 wait = -1;
    for (const QString &id : m_merge.wanted()) {
        Booru &booru = *find(id);
        if (booru.token || booru.resolving)
            continue;
        if (!booru.nextAsk.hasExpired()) {
            const qint64 left = booru.nextAsk.remainingTime();
            wait = wait < 0 ? left : std::min(wait, left);
            continue;
        }
        if (booru.windowKnown)
            request(booru);
        else
            resolve(booru);
    }
    if (wait >= 0)
        m_askTimer.start(int(wait));
}

void MultiFeed::resolve(Booru &booru)
{
    booru.resolving = true;
    const QPointer<MultiFeed> self(this);
    const auto done = [self, id = booru.id](bool ok, const SearchFilters &window,
                                            const QString &code) {
        if (!self || self->m_cancelled)
            return;
        Booru &booru = *self->find(id);
        booru.resolving = false;
        if (ok) {
            booru.filters.fromId = window.fromId;
            booru.filters.toId = window.toId;
            booru.windowKnown = true;
            self->request(booru);
        } else {
            self->fail(booru, code, tr("Posted dates could not be resolved"));
        }
        self->advance();
    };
    m_config.resolveWindow(booru.filters, done);
}

void MultiFeed::request(Booru &booru)
{
    if (!m_source)
        return;
    const QStringList ratings = ratingRestriction(booru.filters);
    const QString query = upstreamQuery(m_config.query, booru.filters);
    const QVariant restriction = ratings.isEmpty() ? QVariant() : QVariant(ratings);
    booru.token = booru.id == m_config.defaultBooru
                      ? m_source->search(query, booru.page, restriction, m_config.blacklist,
                                         booru.id)
                      : m_source->searchMatched(query, booru.page, restriction,
                                                m_config.blacklist, booru.id, booru.matched);
}

void MultiFeed::onSearchFinished(int token, bool ok, const QVariantList &posts, double total,
                                 const QString &message, const QString &code, int fetched,
                                 const QVariantMap &extra)
{
    const auto it = std::find_if(m_boorus.begin(), m_boorus.end(),
                                 [token](const Booru &b) { return b.token == token; });
    if (m_cancelled || it == m_boorus.end())
        return;
    Booru &booru = *it;
    booru.token = 0;
    booru.nextAsk.setRemainingTime(explorePageGapMs);
    if (extra.contains("tagsUsed"))
        booru.tagsUsed = extra.value("tagsUsed").toMap();
    if (!ok) {
        fail(booru, code, message);
        advance();
        return;
    }
    if (booru.matched.isEmpty())
        booru.matched = extra.value("matched").toMap();
    // Short by the booru's page, not by what the reply check kept.
    const int held = fetched < 0 ? int(posts.size()) : fetched;
    if (total > 0)
        booru.count = total;
    else if (booru.page == 0 && held == 0)
        booru.count = 0;
    booru.emptyPages = posts.isEmpty() ? booru.emptyPages + 1 : 0;
    booru.answered = true;
    ++booru.page;

    QList<FeedPost> page;
    for (const QVariant &value : posts) {
        const QVariantMap post = value.toMap();
        FeedPost item;
        item.key = post.value("id").toString();
        item.md5 = post.value("md5").toString();
        if (const QVariant at = post.value("postedAt"); at.isValid() && !at.isNull())
            item.postedAt = qint64(at.toDouble());
        m_posts.insert(item.key, post);
        page.append(item);
    }
    m_merge.pageArrived(booru.id, page, extra.value("dropped").toStringList(),
                        held < explorePageSize || booru.emptyPages >= kMaxEmptyPages);
    advance();
}

void MultiFeed::fail(Booru &booru, const QString &code, const QString &message)
{
    booru.code = code;
    booru.message = message;
    m_merge.failed(booru.id);
}

// ---- posts ----------------------------------------------------------------------------------

void MultiFeed::learn(const QList<FeedTile> &tiles)
{
    if (!m_source)
        return;
    for (const FeedTile &tile : tiles) {
        QVariantMap reference;
        QVariantList others;
        for (const QString &key : tile.copies) {
            const auto post = m_posts.constFind(key);
            if (post == m_posts.constEnd()) // of a restored tile: its tags were never loaded
                continue;
            const QString booru = PostKey::parse(key).booru;
            const QVariantMap copy{
                {"booru", booru}, {"md5", post->value("md5")}, {"tags", post->value("tags")}};
            if (booru != m_config.defaultBooru)
                others.append(copy);
            else if (reference.isEmpty())
                reference = copy;
        }
        if (!reference.isEmpty() && !others.isEmpty())
            m_source->learnFromCopies(reference, others);
    }
}

QVariantMap MultiFeed::tilePost(const FeedTile &tile) const
{
    // The best copy; after a restore it can be one whose post was never loaded: the next then.
    const auto act = std::find_if(tile.copies.cbegin(), tile.copies.cend(),
                                  [this](const QString &key) { return m_posts.contains(key); });
    const QString actKey = act == tile.copies.cend() ? tile.actKey : *act;
    QVariantMap post = m_posts.value(actKey);
    post.remove("actId");
    post.remove("copies");
    post.insert("id", tile.key);
    if (actKey != tile.key)
        post.insert("actId", actKey);
    if (tile.copies.size() > 1) {
        QVariantList copies;
        for (const QString &key : tile.copies)
            copies.append(QVariantMap{{"id", key}, {"booru", PostKey::parse(key).booru}});
        post.insert("copies", copies);
    }
    return post;
}

QVariantList MultiFeed::tilePosts(const QList<FeedTile> &tiles) const
{
    QVariantList out;
    for (const FeedTile &tile : tiles)
        out.append(tilePost(tile));
    return out;
}
