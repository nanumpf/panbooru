#pragma once

#include "core/exploresearch.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <deque>
#include <limits>
#include <optional>
#include <vector>

namespace panbooru::core
{

/// How a Multi-Booru feed orders the boorus' posts.
enum class FeedOrder { Newest, Oldest, Turns };
/// "Newest", "Oldest": by upload date. "Highest score", "Random" and anything else: Turns.
FeedOrder feedOrder(const QString &sort);
/// The order of a search with `query` and the Order filter `sort`. A `sort:` term typed in the
/// query orders the boorus' answers as the filter does: `sort:id:asc` is Oldest, `sort:id` and
/// `sort:id:desc` Newest, any other Turns. Turns too when the search asks for two orders at once.
FeedOrder feedOrder(const QString &query, const QString &sort);

struct FeedPost {
    QString key;                    ///< post key; its booru is PostKey::parse(key).booru
    QString md5;                    ///< "" when unknown: never a duplicate of anything
    std::optional<qint64> postedAt; ///< ms
    bool operator==(const FeedPost &) const = default;
};
struct FeedTile {
    QString key;        ///< the key the tile is shown with, for as long as the feed lives
    QStringList copies; ///< every known copy's key, `key` included, best booru first
    QString actKey;     ///< copies.first(): the copy tags, details, links, notes and saving use
    bool operator==(const FeedTile &) const = default;
};

/// Merges the result pages of several boorus into one feed without duplicates: decides which
/// buffered post is placed next. A placed tile never moves and its key never changes; what
/// arrives later goes below it or joins its copies. No I/O and no clock: the caller brings the
/// pages, the failures and the deadline.
class FeedMerge
{
public:
    enum class State {
        Waiting,   ///< not answered yet
        OnTime,    ///< answered: the feed waits for its next post
        Late,      ///< the feed goes on without it until a page of it arrives
        Exhausted, ///< gave its last page, and nothing of it is buffered
        Failed,    ///< as Late, and not asked again before `retry`
    };

    /// `boorus`: the participants, best first (the default booru, then Settings order).
    FeedMerge(const QStringList &boorus, FeedOrder order, int pageSize = explorePageSize);

    /// A feed restored from stored posts: `shown` are on screen already, `md5ByKey` their md5s.
    /// Call it before the first page.
    void seed(const QList<FeedTile> &shown, const QHash<QString, QString> &md5ByKey);
    /// A page of `booru`, in its own order. `droppedMd5`: the posts of it that failed the reply
    /// check; their other copies are left out too unless already placed. `last`: no page follows.
    void pageArrived(const QString &booru, const QList<FeedPost> &posts,
                     const QStringList &droppedMd5, bool last);
    /// What it gave so far is still placed.
    void failed(const QString &booru);
    void retry(const QString &booru); ///< Failed -> Late (it joins when its page arrives)
    /// The feed stops waiting for the boorus that block it; does nothing unless `blocked`.
    void deadlinePassed();

    struct Step {
        QList<FeedTile> placed;  ///< new tiles, in feed order
        QList<FeedTile> updated; ///< tiles placed by an earlier step that gained a copy
    };
    /// Places what can be placed now, at most `max` tiles; the rest stays buffered. `updated` is
    /// complete whatever `max` is.
    Step take(int max = std::numeric_limits<int>::max());

    /// Boorus holding fewer than `pageSize` posts that can still give more, best first.
    QStringList wanted() const;
    State state(const QString &booru) const; ///< Failed for a booru that does not take part
    /// `take` can place nothing now although some booru has a post buffered.
    bool blocked() const;
    bool ended() const; ///< every booru Exhausted or Failed, nothing buffered
    bool allFailed() const;

private:
    struct Buffered {
        FeedPost post;
        qint64 date = 0; ///< `postedAt`, or the date it takes from the post before it
    };
    struct Booru {
        QString id;
        State state = State::Waiting; ///< never Exhausted: see `stateOf`
        bool last = false;            ///< no page follows
        std::deque<Buffered> buffer;
        std::optional<qint64> lastDate;
    };

    static State stateOf(const Booru &booru);
    static bool blocks(const Booru &booru);
    Booru *find(const QString &id);
    bool anyBuffered() const;
    bool anyBlocks() const;
    /// The booru whose first buffered post comes next; -1 when nothing is buffered.
    int next() const;
    FeedTile place(Booru &from);
    /// Best booru first (copies of one booru in the order they came); `actKey` follows.
    void rankCopies(FeedTile &tile) const;

    std::vector<Booru> m_boorus; ///< best first
    FeedOrder m_order;
    int m_pageSize;
    int m_turn = 0;
    QList<FeedTile> m_tiles;
    QHash<QString, int> m_tileByMd5;
    QSet<QString> m_keys;     ///< every key buffered or placed so far
    QSet<QString> m_excluded; ///< md5s of dropped posts that had no tile
    QSet<int> m_updated;      ///< tiles that gained a copy since the last `take`
};

} // namespace panbooru::core
