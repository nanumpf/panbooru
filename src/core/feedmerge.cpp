#include "core/feedmerge.h"

#include "core/postkey.h"

#include <QRegularExpression>

#include <algorithm>

namespace panbooru::core
{

FeedOrder feedOrder(const QString &sort)
{
    if (sort == QLatin1String("Newest"))
        return FeedOrder::Newest;
    if (sort == QLatin1String("Oldest"))
        return FeedOrder::Oldest;
    return FeedOrder::Turns;
}

FeedOrder feedOrder(const QString &query, const QString &sort)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    static const QLatin1String key("sort:");
    std::optional<FeedOrder> asked;
    if (sort != QLatin1String("Newest")) // sends no term
        asked = feedOrder(sort);
    for (const QString &term : query.toLower().split(space, Qt::SkipEmptyParts)) {
        if (!term.startsWith(key))
            continue;
        const QString by = term.sliced(key.size());
        const FeedOrder typed = by == QLatin1String("id:asc") ? FeedOrder::Oldest
                                : by == QLatin1String("id") || by == QLatin1String("id:desc")
                                    ? FeedOrder::Newest
                                    : FeedOrder::Turns;
        if (asked.value_or(typed) != typed)
            return FeedOrder::Turns;
        asked = typed;
    }
    return asked.value_or(FeedOrder::Newest);
}

FeedMerge::FeedMerge(const QStringList &boorus, FeedOrder order, int pageSize)
    : m_order(order), m_pageSize(pageSize)
{
    for (const QString &id : boorus) {
        Booru booru;
        booru.id = id;
        m_boorus.push_back(std::move(booru));
    }
}

void FeedMerge::seed(const QList<FeedTile> &shown, const QHash<QString, QString> &md5ByKey)
{
    for (const FeedTile &tile : shown) {
        const int index = int(m_tiles.size());
        m_tiles.append(tile);
        for (const QString &key : QStringList{tile.key} + tile.copies) {
            m_keys.insert(key);
            const QString md5 = md5ByKey.value(key);
            if (!md5.isEmpty() && !m_tileByMd5.contains(md5))
                m_tileByMd5.insert(md5, index);
        }
    }
}

void FeedMerge::pageArrived(const QString &booru, const QList<FeedPost> &posts,
                            const QStringList &droppedMd5, bool last)
{
    Booru *from = find(booru);
    if (!from)
        return;
    from->state = State::OnTime;
    from->last = from->last || last;

    // A failing copy of a tile already placed is ignored: the tile's other copies may still come.
    QSet<QString> dropped;
    for (const QString &md5 : droppedMd5)
        if (!md5.isEmpty() && !m_tileByMd5.contains(md5))
            dropped.insert(md5);
    if (!dropped.isEmpty()) {
        m_excluded.unite(dropped);
        for (Booru &b : m_boorus)
            std::erase_if(b.buffer,
                          [&](const Buffered &item) { return dropped.contains(item.post.md5); });
    }

    for (const FeedPost &post : posts) {
        // Also of a post that is left out: the next one may take its date.
        if (post.postedAt)
            from->lastDate = post.postedAt;
        if (m_keys.contains(post.key) || m_excluded.contains(post.md5))
            continue;
        m_keys.insert(post.key);
        if (const auto tile = m_tileByMd5.constFind(post.md5); tile != m_tileByMd5.cend()) {
            m_tiles[*tile].copies.append(post.key);
            rankCopies(m_tiles[*tile]);
            m_updated.insert(*tile);
            continue;
        }
        // Without any date before it, a post comes at once.
        const qint64 atOnce = m_order == FeedOrder::Oldest ? std::numeric_limits<qint64>::min()
                                                           : std::numeric_limits<qint64>::max();
        from->buffer.push_back({post, from->lastDate.value_or(atOnce)});
    }
}

void FeedMerge::failed(const QString &booru)
{
    if (Booru *b = find(booru))
        b->state = State::Failed;
}

void FeedMerge::retry(const QString &booru)
{
    if (Booru *b = find(booru); b && b->state == State::Failed)
        b->state = State::Late;
}

void FeedMerge::deadlinePassed()
{
    if (!blocked())
        return;
    for (Booru &b : m_boorus)
        if (blocks(b))
            b.state = State::Late;
}

FeedMerge::Step FeedMerge::take(int max)
{
    Step step;
    QList<int> updated(m_updated.cbegin(), m_updated.cend());
    m_updated.clear();
    std::sort(updated.begin(), updated.end());
    for (int index : std::as_const(updated))
        step.updated.append(m_tiles.at(index));

    while (step.placed.size() < max && !anyBlocks()) {
        const int index = next();
        if (index < 0)
            break;
        m_turn = (index + 1) % int(m_boorus.size());
        step.placed.append(place(m_boorus[size_t(index)]));
    }
    return step;
}

QStringList FeedMerge::wanted() const
{
    QStringList out;
    for (const Booru &b : m_boorus)
        if (!b.last && b.state != State::Failed && std::ssize(b.buffer) < m_pageSize)
            out.append(b.id);
    return out;
}

FeedMerge::State FeedMerge::state(const QString &booru) const
{
    for (const Booru &b : m_boorus)
        if (b.id == booru)
            return stateOf(b);
    return State::Failed;
}

bool FeedMerge::blocked() const
{
    return anyBlocks() && anyBuffered();
}

bool FeedMerge::ended() const
{
    return !anyBuffered() && std::all_of(m_boorus.cbegin(), m_boorus.cend(), [](const Booru &b) {
        const State state = stateOf(b);
        return state == State::Exhausted || state == State::Failed;
    });
}

bool FeedMerge::allFailed() const
{
    return !m_boorus.empty()
           && std::all_of(m_boorus.cbegin(), m_boorus.cend(),
                          [](const Booru &b) { return b.state == State::Failed; });
}

FeedMerge::State FeedMerge::stateOf(const Booru &booru)
{
    if (booru.state != State::Failed && booru.last && booru.buffer.empty())
        return State::Exhausted;
    return booru.state;
}

bool FeedMerge::blocks(const Booru &booru)
{
    const State state = stateOf(booru);
    return state == State::Waiting || (state == State::OnTime && booru.buffer.empty());
}

FeedMerge::Booru *FeedMerge::find(const QString &id)
{
    const auto it = std::find_if(m_boorus.begin(), m_boorus.end(),
                                 [&](const Booru &b) { return b.id == id; });
    return it == m_boorus.end() ? nullptr : &*it;
}

bool FeedMerge::anyBuffered() const
{
    return std::any_of(m_boorus.cbegin(), m_boorus.cend(),
                       [](const Booru &b) { return !b.buffer.empty(); });
}

bool FeedMerge::anyBlocks() const
{
    return std::any_of(m_boorus.cbegin(), m_boorus.cend(), blocks);
}

int FeedMerge::next() const
{
    const int count = int(m_boorus.size());
    int best = -1;
    qint64 bestDate = 0;
    for (int i = 0; i < count; ++i) {
        const int index = m_order == FeedOrder::Turns ? (m_turn + i) % count : i;
        const Booru &b = m_boorus[size_t(index)];
        if (b.buffer.empty())
            continue;
        if (m_order == FeedOrder::Turns)
            return index;
        // Equal dates: the better booru, which comes first here, stays.
        const qint64 date = b.buffer.front().date;
        if (best < 0 || (m_order == FeedOrder::Newest ? date > bestDate : date < bestDate)) {
            best = index;
            bestDate = date;
        }
    }
    return best;
}

FeedTile FeedMerge::place(Booru &from)
{
    const FeedPost post = from.buffer.front().post;
    from.buffer.pop_front();
    FeedTile tile;
    tile.copies.append(post.key);
    if (!post.md5.isEmpty()) {
        for (Booru &b : m_boorus)
            std::erase_if(b.buffer, [&](const Buffered &item) {
                if (item.post.md5 != post.md5)
                    return false;
                tile.copies.append(item.post.key);
                return true;
            });
        m_tileByMd5.insert(post.md5, int(m_tiles.size()));
    }
    rankCopies(tile);
    tile.key = tile.actKey;
    m_tiles.append(tile);
    return tile;
}

void FeedMerge::rankCopies(FeedTile &tile) const
{
    // A booru that does not take part (a copy of a restored tile) comes last.
    const auto rank = [this](const QString &key) {
        const QString booru = PostKey::parse(key).booru;
        return std::find_if(m_boorus.cbegin(), m_boorus.cend(),
                            [&](const Booru &b) { return b.id == booru; })
               - m_boorus.cbegin();
    };
    std::stable_sort(tile.copies.begin(), tile.copies.end(),
                     [&](const QString &a, const QString &b) { return rank(a) < rank(b); });
    tile.actKey = tile.copies.first();
}

} // namespace panbooru::core
