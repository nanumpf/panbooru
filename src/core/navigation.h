#pragma once

#include "core/blacklist.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

namespace panbooru::core
{

/// Port of `navigation.ts`: the exploration views, active view and back/forward history.
/// Every function takes a state and returns the next one; nothing is mutated in place.
///
/// Posts (`ExplorationPost` in TypeScript) stay plain JSON objects (`QJsonObject`) with the
/// fields `id, remoteId?, addedAt?, width, height, tags[], mediaRef, rating?, score?, fileSize?,
/// postedAt?, kind?, mediaType?`. Only `id` matters to navigation and progress logic.

enum class ViewMode { Gallery, Viewer };

QString viewModeName(ViewMode mode);
ViewMode viewModeFromName(const QString &name);

struct AppliedView {
    QString query;
    QStringList rating;
    QStringList media;
    QString sort;
    std::optional<double> seed;
    /// Local `YYYY-MM-DD` days. Empty means no bound.
    QString postedFrom;
    QString postedTo;
    std::optional<qint64> fromId;
    std::optional<qint64> toId;
    /// Native (not in navigation.ts), docs/features/tag-blacklist.md: the effective blacklist
    /// copied in when the search was applied. Next pages, back/forward and the checkpoint keep
    /// it; editing the blacklist affects only the next search. Empty for views applied before
    /// the blacklist existed. In JSON: `blacklist: {tags, ratings}`, written only when not empty.
    BlacklistList blacklist;
    /// Native: the view was searched without the blacklist ("Blacklist off"); no `-term`s are
    /// sent for it, whatever `blacklist` holds. In JSON: `blacklistOff: true`, written only when
    /// true.
    bool blacklistOff = false;

    bool operator==(const AppliedView &) const = default;
};

/// Item id plus offset inside that item.
struct ScrollAnchor {
    QString id;
    double offset = 0;

    bool operator==(const ScrollAnchor &) const = default;
};

struct ExplorationView {
    QString id;
    QString query;
    QJsonArray posts;
    std::optional<QString> postId;
    ViewMode mode = ViewMode::Gallery;
    double scroll = 0;
    std::optional<ScrollAnchor> scrollAnchor;
    /// Furthest 1-based result position reached.
    std::optional<qint64> furthest;
    /// Gelbooru's total match count when it reported one.
    std::optional<qint64> total;
    /// Native (not in navigation.ts): the post last opened in the viewer, in either direction.
    std::optional<QString> lastViewedId;
    std::optional<AppliedView> applied;
    /// Native: the booru the view searches (core::PostKey::booru), kept apart from `applied`.
    /// Empty means Gelbooru. In JSON: `booru`, written only for a booru other than Gelbooru.
    QString booru;
    /// Native: the view searches every usable booru at once. In JSON: `multi: true`, written only
    /// when true.
    bool multi = false;
    /// Native: booru ids left out of this view's Multi-Booru search (normalized ids, "gelbooru"
    /// included). Kept while `multi` is off. In JSON: `leftOut`, written only when not empty.
    QStringList leftOut;

    bool operator==(const ExplorationView &) const = default;
};

struct HistoryEntry {
    QString id;
    QString query;
    /// Native (not in navigation.ts): the search as it was applied, so that back and forward bring
    /// its filters, order and blacklist back; nothing for a query that was never searched. Without
    /// resolved post ids (`fromId`, `toId`): the view may be on another booru by then. History is
    /// never saved, and not in `navigationToJson`.
    std::optional<AppliedView> applied = std::nullopt;

    bool operator==(const HistoryEntry &) const = default;
};

struct NavigationState {
    QList<ExplorationView> views;
    QString activeId;
    QList<HistoryEntry> past;
    QList<HistoryEntry> future;
    int side = 246;
    /// Native (not in navigation.ts): ids of views that were active before the current one, most
    /// recent first, never the active id. Closing the active view selects the first that is still
    /// open (as in Zen's `zen.tabs.select-recently-used-on-close`). Not saved; empty after a
    /// restore.
    QStringList recent;

    bool operator==(const NavigationState &) const = default;
};

/// Source of new view ids (a random UUID without braces by default). Tests install a counter.
void setViewIdGenerator(std::function<QString()> generator);
QString newViewId();

AppliedView cloneApplied(const AppliedView &applied);

NavigationState createNavigation();
/// The new view searches `booru` (native; empty or "gelbooru": Gelbooru).
NavigationState newView(const NavigationState &state, const QString &query,
                        bool background = false, const QString &booru = {});
/// Closing the active view selects the most recently active remaining view; when none is known,
/// the view after it, else the one before (native; navigation.ts selected the first view).
NavigationState closeView(const NavigationState &state, const QString &id);
/// Native: make `id` active and remember the previous active view as the most recent one.
NavigationState chooseView(const NavigationState &state, const QString &id);
NavigationState replaceTag(const NavigationState &state, const QString &tag);
NavigationState appendTag(const NavigationState &state, const QString &tag);
/// Native: both also restore the entry's `applied` search. Whether the blacklist is switched off
/// stays as it is in the view (docs/features/tag-blacklist.md: the switch belongs to the tab).
/// Native: a step belongs to its entry's view and is taken there: that view becomes the active one,
/// and other views keep their searches. Entries that lead nowhere (their view is closed, or it is
/// the active one and shows that very search) are dropped on the way.
NavigationState back(const NavigationState &state);
NavigationState forward(const NavigationState &state);
/// Native: how many entries of `past` (`future`) are left without the nearest ones that lead
/// nowhere; 0 when back() (forward()) has nowhere to go.
int backLength(const NavigationState &state);
int forwardLength(const NavigationState &state);
NavigationState openPost(const NavigationState &state, const QString &postId);
NavigationState closeViewer(const NavigationState &state);
/// Current workspace only. History stacks stay empty.
NavigationState restoreNavigation(const QList<ExplorationView> &views, const QString &activeId);

/// The active view, or the first one when `activeId` matches nothing. The list must not be empty.
const ExplorationView &activeView(const NavigationState &state);
int indexOfView(const NavigationState &state, const QString &id);

// JSON forms (the shapes used in checkpoints and by the test vectors).
QJsonObject appliedToJson(const AppliedView &applied);
std::optional<AppliedView> appliedFromJson(const QJsonValue &value);
QJsonObject viewToJson(const ExplorationView &view);
/// A JSON array of booru ids as `ExplorationView::leftOut` holds it: normalized, without repeats;
/// anything that is not a booru id is dropped (also a value that is no array).
QStringList leftOutFromJson(const QJsonValue &value);
ExplorationView viewFromJson(const QJsonObject &object);
QJsonObject navigationToJson(const NavigationState &state);

} // namespace panbooru::core
