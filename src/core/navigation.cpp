#include "core/navigation.h"

#include "core/postkey.h"

#include <QJsonValue>
#include <QUuid>
#include <algorithm>
#include <cmath>

namespace panbooru::core
{

namespace
{

std::function<QString()> &generator()
{
    static std::function<QString()> value;
    return value;
}

ExplorationView makeView(const QString &query = {})
{
    ExplorationView view;
    view.id = newViewId();
    view.query = query;
    return view;
}

int activeIndex(const NavigationState &state)
{
    const int index = indexOfView(state, state.activeId);
    return index < 0 ? 0 : index;
}

HistoryEntry entryOf(const ExplorationView &view)
{
    HistoryEntry entry{view.id, view.query};
    if (view.applied && view.applied->query == view.query) {
        entry.applied = view.applied;
        entry.applied->fromId.reset();
        entry.applied->toId.reset();
    }
    return entry;
}

NavigationState remember(NavigationState state)
{
    state.past.push_back(entryOf(state.views.at(activeIndex(state))));
    state.future.clear();
    return state;
}

NavigationState setQuery(NavigationState state, const QString &query)
{
    for (ExplorationView &view : state.views) {
        if (view.id != state.activeId)
            continue;
        view.query = query;
        view.mode = ViewMode::Gallery;
        view.postId.reset();
        view.scroll = 0;
        view.scrollAnchor.reset();
    }
    return state;
}

NavigationState restore(NavigationState state, const HistoryEntry &entry)
{
    state = setQuery(std::move(state), entry.query);
    if (!entry.applied)
        return state;
    for (ExplorationView &view : state.views) {
        if (view.id != state.activeId)
            continue;
        const bool off = view.applied && view.applied->blacklistOff;
        view.applied = entry.applied;
        view.applied->blacklistOff = off;
    }
    return state;
}

/// Whether going to `entry` would leave its view as it is. The blacklist switch is not compared:
/// restore() leaves it alone.
bool shows(const ExplorationView &view, const HistoryEntry &entry)
{
    HistoryEntry shown = entryOf(view);
    if (shown.applied && entry.applied)
        shown.applied->blacklistOff = entry.applied->blacklistOff;
    return shown == entry;
}

bool leadsSomewhere(const NavigationState &state, const HistoryEntry &entry)
{
    const int index = indexOfView(state, entry.id);
    return index >= 0 &&
           (index != activeIndex(state) || !shows(state.views.at(index), entry));
}

/// What going to `entry` leaves, for the opposite direction: the search its view shows now, or,
/// when that already is the entry's, the view that is left.
HistoryEntry undoneBy(const NavigationState &state, const HistoryEntry &entry)
{
    const ExplorationView &view = state.views.at(indexOfView(state, entry.id));
    return entryOf(shows(view, entry) ? activeView(state) : view);
}

NavigationState step(const NavigationState &state, const HistoryEntry &entry)
{
    const bool shown = shows(state.views.at(indexOfView(state, entry.id)), entry);
    const NavigationState next = chooseView(state, entry.id);
    return shown ? next : restore(next, entry);
}

QJsonArray toArray(const QStringList &list)
{
    QJsonArray array;
    for (const QString &item : list)
        array.append(item);
    return array;
}

QJsonArray historyToJson(const QList<HistoryEntry> &entries)
{
    QJsonArray array;
    for (const HistoryEntry &entry : entries)
        array.append(QJsonObject{{"id", entry.id}, {"query", entry.query}});
    return array;
}

} // namespace

QString viewModeName(ViewMode mode)
{
    return mode == ViewMode::Viewer ? QStringLiteral("viewer") : QStringLiteral("gallery");
}

ViewMode viewModeFromName(const QString &name)
{
    return name == QLatin1String("viewer") ? ViewMode::Viewer : ViewMode::Gallery;
}

void setViewIdGenerator(std::function<QString()> value)
{
    generator() = std::move(value);
}

QString newViewId()
{
    if (generator())
        return generator()();
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

AppliedView cloneApplied(const AppliedView &applied)
{
    return applied;
}

int indexOfView(const NavigationState &state, const QString &id)
{
    for (int i = 0; i < state.views.size(); ++i)
        if (state.views.at(i).id == id)
            return i;
    return -1;
}

const ExplorationView &activeView(const NavigationState &state)
{
    return state.views.at(activeIndex(state));
}

NavigationState createNavigation()
{
    NavigationState state;
    ExplorationView first = makeView();
    state.activeId = first.id;
    state.views.append(std::move(first));
    return state;
}

NavigationState newView(const NavigationState &state, const QString &query, bool background,
                        const QString &booru)
{
    ExplorationView created = makeView(query);
    created.booru = storedBooru(booru);
    if (background) {
        NavigationState next = state;
        const int index = indexOfView(state, state.activeId);
        next.views.insert(index < 0 ? 0 : index + 1, std::move(created));
        return next;
    }
    const QString id = created.id;
    NavigationState next = remember(state);
    next.views.prepend(std::move(created));
    return chooseView(next, id);
}

NavigationState closeView(const NavigationState &state, const QString &id)
{
    NavigationState next = state;
    next.views.clear();
    for (const ExplorationView &view : state.views)
        if (view.id != id)
            next.views.append(view);
    next.recent.removeAll(id);
    if (next.views.isEmpty()) {
        ExplorationView empty = makeView();
        next.activeId = empty.id;
        next.views.append(std::move(empty));
        next.recent.clear();
        return next;
    }
    if (state.activeId != id)
        return next;
    // Zen: the most recently used remaining view, else Firefox's next view, else the previous one.
    while (!next.recent.isEmpty()) {
        const QString candidate = next.recent.takeFirst();
        if (indexOfView(next, candidate) >= 0) {
            next.activeId = candidate;
            return next;
        }
    }
    const int closed = indexOfView(state, id);
    next.activeId = next.views.at(std::clamp(closed, 0, int(next.views.size()) - 1)).id;
    return next;
}

NavigationState chooseView(const NavigationState &state, const QString &id)
{
    if (indexOfView(state, id) < 0 || state.activeId == id)
        return state;
    NavigationState next = state;
    next.recent.removeAll(id);
    next.recent.removeAll(state.activeId);
    if (indexOfView(state, state.activeId) >= 0)
        next.recent.prepend(state.activeId);
    next.activeId = id;
    return next;
}

NavigationState replaceTag(const NavigationState &state, const QString &tag)
{
    return setQuery(remember(state), tag);
}

NavigationState appendTag(const NavigationState &state, const QString &tag)
{
    const QString query = (activeView(state).query + QLatin1Char(' ') + tag).trimmed();
    return replaceTag(state, query);
}

int backLength(const NavigationState &state)
{
    int length = int(state.past.size());
    while (length > 0 && !leadsSomewhere(state, state.past.at(length - 1)))
        --length;
    return length;
}

int forwardLength(const NavigationState &state)
{
    int length = int(state.future.size());
    while (length > 0 && !leadsSomewhere(state, state.future.at(state.future.size() - length)))
        --length;
    return length;
}

NavigationState back(const NavigationState &state)
{
    NavigationState next = state;
    next.past.resize(backLength(state));
    if (next.past.isEmpty())
        return next;
    const HistoryEntry previous = next.past.takeLast();
    next.future.push_front(undoneBy(state, previous));
    return step(next, previous);
}

NavigationState forward(const NavigationState &state)
{
    NavigationState next = state;
    next.future = state.future.last(forwardLength(state));
    if (next.future.isEmpty())
        return next;
    const HistoryEntry following = next.future.takeFirst();
    next.past.push_back(undoneBy(state, following));
    return step(next, following);
}

NavigationState openPost(const NavigationState &state, const QString &postId)
{
    NavigationState next = state;
    for (ExplorationView &view : next.views) {
        if (view.id != state.activeId)
            continue;
        view.mode = ViewMode::Viewer;
        view.postId = postId;
    }
    return next;
}

NavigationState closeViewer(const NavigationState &state)
{
    NavigationState next = state;
    for (ExplorationView &view : next.views)
        if (view.id == state.activeId)
            view.mode = ViewMode::Gallery;
    return next;
}

NavigationState restoreNavigation(const QList<ExplorationView> &views, const QString &activeId)
{
    if (views.isEmpty())
        return createNavigation();
    NavigationState state;
    state.views = views;
    state.activeId = indexOfView(state, activeId) >= 0 ? activeId : views.first().id;
    return state;
}

QJsonObject appliedToJson(const AppliedView &applied)
{
    QJsonObject object{{"query", applied.query},
                       {"rating", toArray(applied.rating)},
                       {"media", toArray(applied.media)},
                       {"sort", applied.sort}};
    if (applied.seed)
        object.insert("seed", *applied.seed);
    if (!applied.postedFrom.isEmpty())
        object.insert("postedFrom", applied.postedFrom);
    if (!applied.postedTo.isEmpty())
        object.insert("postedTo", applied.postedTo);
    if (applied.fromId)
        object.insert("fromId", double(*applied.fromId));
    if (applied.toId)
        object.insert("toId", double(*applied.toId));
    if (!applied.blacklist.isEmpty())
        object.insert("blacklist", blacklistToJson(applied.blacklist));
    if (applied.blacklistOff)
        object.insert("blacklistOff", true);
    return object;
}

std::optional<AppliedView> appliedFromJson(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    AppliedView applied;
    applied.query = object.value("query").toString();
    applied.sort = object.value("sort").toString();
    for (const QJsonValue &item : object.value("rating").toArray())
        applied.rating.append(item.toString());
    for (const QJsonValue &item : object.value("media").toArray())
        applied.media.append(item.toString());
    if (object.value("seed").isDouble())
        applied.seed = object.value("seed").toDouble();
    applied.postedFrom = object.value("postedFrom").toString();
    applied.postedTo = object.value("postedTo").toString();
    if (object.value("fromId").isDouble())
        applied.fromId = qint64(object.value("fromId").toDouble());
    if (object.value("toId").isDouble())
        applied.toId = qint64(object.value("toId").toDouble());
    applied.blacklist = blacklistFromJson(object.value("blacklist"));
    applied.blacklistOff = object.value("blacklistOff").toBool();
    return applied;
}

QStringList leftOutFromJson(const QJsonValue &value)
{
    QStringList texts;
    for (const QJsonValue &item : value.toArray())
        if (item.isString())
            texts.append(item.toString());
    return normalizedBoorus(texts);
}

QJsonObject viewToJson(const ExplorationView &view)
{
    QJsonObject object{
        {"id", view.id},
        {"query", view.query},
        {"posts", view.posts},
        {"postId", view.postId ? QJsonValue(*view.postId) : QJsonValue()},
        {"mode", viewModeName(view.mode)},
        {"scroll", view.scroll},
        {"scrollAnchor", view.scrollAnchor
                             ? QJsonValue(QJsonObject{{"id", view.scrollAnchor->id},
                                                      {"offset", view.scrollAnchor->offset}})
                             : QJsonValue()}};
    if (view.furthest)
        object.insert("furthest", double(*view.furthest));
    if (view.total)
        object.insert("total", double(*view.total));
    if (view.lastViewedId && !view.lastViewedId->isEmpty())
        object.insert("lastViewedId", *view.lastViewedId);
    if (view.applied)
        object.insert("applied", appliedToJson(*view.applied));
    if (const QString booru = storedBooru(view.booru); !booru.isEmpty())
        object.insert("booru", booru);
    if (view.multi)
        object.insert("multi", true);
    if (!view.leftOut.isEmpty())
        object.insert("leftOut", QJsonArray::fromStringList(view.leftOut));
    return object;
}

ExplorationView viewFromJson(const QJsonObject &object)
{
    ExplorationView view;
    view.id = object.value("id").toString();
    view.query = object.value("query").toString();
    view.posts = object.value("posts").toArray();
    if (object.value("postId").isString())
        view.postId = object.value("postId").toString();
    view.mode = viewModeFromName(object.value("mode").toString());
    view.scroll = object.value("scroll").toDouble();
    const QJsonObject anchor = object.value("scrollAnchor").toObject();
    if (object.value("scrollAnchor").isObject())
        view.scrollAnchor =
            ScrollAnchor{anchor.value("id").toString(), anchor.value("offset").toDouble()};
    const auto whole = [](const QJsonValue &value) {
        return value.isDouble() && std::floor(value.toDouble()) == value.toDouble();
    };
    if (whole(object.value("furthest")))
        view.furthest = qint64(object.value("furthest").toDouble());
    if (whole(object.value("total")))
        view.total = qint64(object.value("total").toDouble());
    if (const QString lastViewed = object.value("lastViewedId").toString(); !lastViewed.isEmpty())
        view.lastViewedId = lastViewed;
    view.applied = appliedFromJson(object.value("applied"));
    view.booru = storedBooru(object.value("booru").toString());
    view.multi = object.value("multi").toBool();
    view.leftOut = leftOutFromJson(object.value("leftOut"));
    return view;
}

QJsonObject navigationToJson(const NavigationState &state)
{
    QJsonArray views;
    for (const ExplorationView &view : state.views)
        views.append(viewToJson(view));
    return {{"views", views},
            {"activeId", state.activeId},
            {"past", historyToJson(state.past)},
            {"future", historyToJson(state.future)},
            {"side", state.side}};
}

} // namespace panbooru::core
