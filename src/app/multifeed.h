#pragma once

#include "core/blacklist.h"
#include "core/exploresearch.h"
#include "core/feedmerge.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <vector>

class SourceController;

/// The Multi-Booru feed of one view: one page stream per booru through `SourceController`, merged
/// by core::FeedMerge into one list without duplicates. ExploreSearch owns one per Multi-Booru
/// view and stores what it places.
///
/// Demand: `start` and each `more` ask for `kScreenPosts` posts. Without demand nothing is placed
/// and only each booru's buffer is filled, so a feed never walks a whole result by itself. While
/// the demand waits for a slow booru although others have posts, it waits `kFirstScreenWaitMs`
/// and then goes on without it; that booru joins below when it answers.
///
/// Requests: one at a time per booru, at least core::explorePageGapMs after its last answer. A
/// failed request (a posted-day lookup too) fails that booru alone, which is not asked again
/// before `retry`. Every booru but the default one is searched with its own tag names
/// (SourceController::searchMatched); a booru's first answer settles them for all its pages. The
/// feed takes no part in choosing the boorus. The only thing it has stored is what a tile with
/// copies teaches about tag names (SourceController::learnFromCopies).
class MultiFeed : public QObject
{
    Q_OBJECT
public:
    /// `window`: only `fromId` / `toId` count. `code`: the backend's code when the lookup failed.
    using WindowHandler = std::function<void(bool ok, const panbooru::core::SearchFilters &window,
                                             const QString &code)>;
    struct Config {
        QString query; ///< the view's visible query
        panbooru::core::SearchFilters filters;
        panbooru::core::BlacklistList blacklist; ///< the list the view was applied with
        QStringList boorus;                      ///< participants, best first
        QString defaultBooru; ///< its tag names are the ones typed: searched as typed
        QVariantList shown; ///< stored posts when the feed is restored, else empty
        /// Looks up the filters' posted days on their booru (ExploreSearch::resolveWindow);
        /// needed for dated filters only. May answer at once, or after the feed is gone.
        std::function<void(const panbooru::core::SearchFilters &, WindowHandler)> resolveWindow;
    };
    MultiFeed(SourceController *source, const Config &config, QObject *parent = nullptr);
    ~MultiFeed() override;

    void start(); ///< first pages of every booru
    void more();  ///< the gallery wants more posts; ignored while some are still to come
    /// Asks a failed booru's failed page again; it joins below what is shown.
    void retry(const QString &booru);
    void cancel(); ///< nothing is asked or emitted afterwards

    /// [{id, state: "loading" | "ok" | "failed" | "ended", code, count}]: `count` is the site's
    /// total for this search, -1 when it gave none.
    QVariantList booruStates() const;
    /// Which tag stands for a plain tag of the query on a booru.
    struct TagUse {
        enum class State { Unknown, Same, Translated, Missing } state = State::Unknown;
        QString used; ///< the booru's tag; empty when Unknown or Missing
        bool operator==(const TagUse &) const = default;
    };
    QString defaultBooru() const { return m_config.defaultBooru; }
    /// From the booru's answers: Unknown before the first one that says it. Always Same on the
    /// default booru.
    TagUse tagUse(const QString &booru, const QString &tag) const;
    /// Something was placed (or restored), or the feed ended or failed.
    bool firstScreenDone() const { return m_anyPlaced || ended(); }
    bool ended() const { return m_merge.ended(); } ///< also when every booru failed
    bool placing() const { return m_demand > 0 && !ended(); } ///< posts asked for are to come
    /// Every booru failed and nothing is left to place.
    bool allFailed() const { return m_merge.allFailed() && m_merge.ended(); }
    /// Why the best booru failed, as a message ("" while it has not).
    QString failureMessage() const;

    static constexpr int kFirstScreenWaitMs = 300;
    static constexpr int kScreenPosts = panbooru::core::explorePageSize;
    /// For tests: waits `ms` instead of kFirstScreenWaitMs.
    void setWaitMs(int ms) { m_waitTimer.setInterval(ms); }

signals:
    void placed(const QVariantList &posts);  ///< new posts, in feed order
    void updated(const QVariantList &posts); ///< shown posts that gained a copy (same `id`)
    void changed(); ///< booruStates, firstScreenDone, ended or placing changed
    void failedAll(const QString &code); ///< every booru failed: the code of the best booru

private:
    /// Full pages of one booru in a row whose every post the reply check dropped before the
    /// booru counts as ended.
    static constexpr int kMaxEmptyPages = 10;

    struct Booru {
        QString id;
        panbooru::core::SearchFilters filters; ///< on this booru, its window once known
        bool windowKnown = false;              ///< undated, or the posted days are looked up
        bool resolving = false;                ///< a window lookup is out
        int token = 0;                         ///< the search that is out, 0: none
        int page = 0;                          ///< the next page to ask
        QDeadlineTimer nextAsk;                ///< expired: the page gap is over
        int emptyPages = 0;                    ///< kMaxEmptyPages
        QVariantMap matched; ///< `extra.matched` of its first answer: one result, one query
        QVariantMap tagsUsed; ///< `extra.tagsUsed` of its last answer that had it
        bool answered = false;                 ///< a page came since the start or the last retry
        QString code;                          ///< why it failed
        QString message;
        double count = -1;
    };
    struct Reported {
        QVariantList states;
        bool firstScreenDone = false;
        bool ended = false;
        bool placing = false;
        bool operator==(const Reported &) const = default;
    };

    Booru *find(const QString &id);
    const Booru *find(const QString &id) const;
    void seed(const QVariantList &shown);
    /// Places what can be placed, asks what is wanted and reports it. Every event ends here; a
    /// call from within (a slot, a lookup that answers at once) runs after the current one.
    void advance();
    void round();
    void ask();
    void resolve(Booru &booru);
    void request(Booru &booru);
    void onSearchFinished(int token, bool ok, const QVariantList &posts, double total,
                          const QString &message, const QString &code, int fetched,
                          const QVariantMap &extra);
    void fail(Booru &booru, const QString &code, const QString &message);
    /// Hands over the copies of each tile that has one on the default booru and one elsewhere.
    void learn(const QList<panbooru::core::FeedTile> &tiles);
    /// The post map of a tile: its acting copy's, shown under the tile's key.
    QVariantMap tilePost(const panbooru::core::FeedTile &tile) const;
    QVariantList tilePosts(const QList<panbooru::core::FeedTile> &tiles) const;

    QPointer<SourceController> m_source;
    Config m_config;
    panbooru::core::FeedMerge m_merge;
    std::vector<Booru> m_boorus;          ///< best first
    QHash<QString, QVariantMap> m_posts;  ///< every post received, by its key
    int m_demand = 0;                     ///< posts asked for and not placed yet
    bool m_anyPlaced = false;
    bool m_allFailed = false;             ///< failedAll was emitted
    bool m_cancelled = false;
    bool m_advancing = false;
    bool m_again = false;
    QTimer m_waitTimer; ///< kFirstScreenWaitMs
    QTimer m_askTimer;  ///< the page gap of the booru that may be asked next
    Reported m_reported;
};
