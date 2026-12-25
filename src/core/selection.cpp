#include "core/selection.h"

#include <QJsonArray>
#include <QUrl>

namespace panbooru::core
{

namespace
{

QJsonArray toArray(const QStringList &list)
{
    QJsonArray array;
    for (const QString &item : list)
        array.append(item);
    return array;
}

} // namespace

QString selectionSourceName(SelectionSource source)
{
    switch (source) {
    case SelectionSource::Favorites:
        return QStringLiteral("favorites");
    case SelectionSource::Album:
        return QStringLiteral("album");
    default:
        return QStringLiteral("gelbooru");
    }
}

SelectionSource selectionSourceFromName(const QString &name)
{
    if (name == QLatin1String("favorites"))
        return SelectionSource::Favorites;
    if (name == QLatin1String("album"))
        return SelectionSource::Album;
    return SelectionSource::Gelbooru;
}

void SelectionStore::clear(Record &record)
{
    record.allQuery = false;
    record.anchor.clear();
    record.hasAnchor = false;
    record.ids.clear();
    record.excluded.clear();
    record.excludedOrder.clear();
    record.query.reset();
}

SelectionSnapshot SelectionStore::snapshot(const QString &key) const
{
    const auto found = m_records.constFind(key);
    if (found == m_records.constEnd())
        return {};
    const Record &r = *found;
    return {r.active, r.allQuery, int(r.excluded.size()), int(r.ids.size())};
}

QString SelectionStore::label(const QString &key) const
{
    const SelectionSnapshot snap = snapshot(key);
    if (!snap.active)
        return {};
    if (snap.allQuery && snap.excluded == 0)
        return QStringLiteral("All");
    return QString::number(snap.count);
}

bool SelectionStore::selected(const Record *record, const QString &id) const
{
    if (!record || !record->active)
        return false;
    if (record->allQuery)
        return !record->excluded.contains(id);
    return record->ids.contains(id);
}

bool SelectionStore::isSelected(const QString &key, const QString &id) const
{
    const auto found = m_records.constFind(key);
    return selected(found == m_records.constEnd() ? nullptr : &*found, id);
}

QStringList SelectionStore::selectedIds(const QString &key, const QStringList &ordered) const
{
    QStringList out;
    for (const QString &id : ordered)
        if (isSelected(key, id))
            out.append(id);
    return out;
}

void SelectionStore::exit(const QString &key)
{
    Record &r = record(key);
    r.active = false;
    clear(r);
}

void SelectionStore::deselectAll(const QString &key)
{
    Record &r = record(key);
    r.active = true;
    clear(r);
}

void SelectionStore::selectLoaded(const QString &key, const QStringList &ordered,
                                  const std::optional<SelectionQuery> &query)
{
    Record &r = record(key);
    r.active = true;
    r.allQuery = !(query && query->multi);
    r.excluded.clear();
    r.excludedOrder.clear();
    r.ids.clear();
    for (const QString &id : ordered)
        r.ids.insert(id);
    r.hasAnchor = !ordered.isEmpty();
    r.anchor = ordered.isEmpty() ? QString() : ordered.last();
    r.query = r.allQuery ? query : std::nullopt;
}

std::optional<SelectionQuery> SelectionStore::selectionQuery(const QString &key) const
{
    const auto found = m_records.constFind(key);
    if (found == m_records.constEnd() || !found->active || !found->allQuery || !found->query)
        return std::nullopt;
    return found->query;
}

QStringList SelectionStore::excludedIds(const QString &key) const
{
    const auto found = m_records.constFind(key);
    if (found == m_records.constEnd() || !found->active || !found->allQuery)
        return {};
    return found->excludedOrder;
}

void SelectionStore::adoptLoaded(const QString &key, const QStringList &ordered)
{
    auto found = m_records.find(key);
    if (found == m_records.end() || !found->active || !found->allQuery)
        return;
    for (const QString &id : ordered)
        if (!found->excluded.contains(id))
            found->ids.insert(id);
}

void SelectionStore::forgetIds(const QString &key, const QStringList &ids)
{
    auto found = m_records.find(key);
    if (found == m_records.end())
        return;
    Record &r = *found;
    for (const QString &id : ids) {
        r.ids.remove(id);
        if (r.excluded.remove(id))
            r.excludedOrder.removeOne(id);
    }
    if (r.hasAnchor && ids.contains(r.anchor)) {
        r.anchor.clear();
        r.hasAnchor = false;
    }
    if (r.ids.isEmpty() && !(r.allQuery && r.query))
        exit(key);
}

void SelectionStore::selectOne(Record &record, const QString &id)
{
    if (record.excluded.remove(id))
        record.excludedOrder.removeOne(id);
    record.ids.insert(id);
}

void SelectionStore::deselectOne(Record &record, const QString &id)
{
    record.ids.remove(id);
    if (record.allQuery && !record.excluded.contains(id)) {
        record.excluded.insert(id);
        record.excludedOrder.append(id);
    }
}

ClickResult SelectionStore::galleryClick(const QString &key, const QString &id,
                                         const QStringList &ordered, const ClickEvent &event)
{
    Record &r = record(key);
    const bool modified = event.meta || event.ctrl;
    if (!r.active) {
        if (!event.shift && !modified)
            return ClickResult::Open;
        r.active = true;
    }
    if (event.shift) {
        const QString anchor = r.hasAnchor && ordered.contains(r.anchor) ? r.anchor : id;
        const qsizetype start = ordered.indexOf(anchor);
        const qsizetype end = ordered.indexOf(id);
        if (start >= 0 && end >= 0) {
            const qsizetype from = std::min(start, end);
            const qsizetype to = std::max(start, end);
            const QStringList range = ordered.mid(from, to - from + 1);
            if (!isSelected(key, id)) {
                for (const QString &item : range)
                    selectOne(r, item);
            } else {
                for (const QString &item : range)
                    if (item != id)
                        deselectOne(r, item);
                selectOne(r, id);
            }
        } else {
            selectOne(r, id);
        }
        r.anchor = id;
        r.hasAnchor = true;
        return ClickResult::Select;
    }
    if (isSelected(key, id))
        deselectOne(r, id);
    else
        selectOne(r, id);
    r.anchor = id;
    r.hasAnchor = true;
    return ClickResult::Select;
}

QStringList SelectionStore::carryDrag(const QString &key, const QString &id,
                                      const QStringList &ordered) const
{
    if (isSelected(key, id)) {
        const QStringList chosen = selectedIds(key, ordered);
        if (!chosen.isEmpty())
            return chosen;
    }
    return ordered.contains(id) ? QStringList{id} : QStringList{};
}

QJsonObject selectionQueryBody(const SelectionQuery &query, const QStringList &excluded,
                               const QString &timeZone)
{
    QJsonObject body{{"source", selectionSourceName(query.source)},
                     {"query", query.query},
                     {"rating", toArray(query.rating)},
                     {"media", toArray(query.media)},
                     {"sort", query.sort},
                     {"excludedIds", toArray(excluded)}};
    if (!query.sourceAlbumId.isEmpty())
        body.insert("sourceAlbumId", query.sourceAlbumId);
    if (!query.postedFrom.isEmpty())
        body.insert("postedFrom", query.postedFrom);
    if (!query.postedTo.isEmpty())
        body.insert("postedTo", query.postedTo);
    if ((!query.postedFrom.isEmpty() || !query.postedTo.isEmpty()) && !timeZone.isEmpty())
        body.insert("timeZone", timeZone);
    if (query.sort == QLatin1String("Random"))
        body.insert("seed", query.seed);
    if (const QString booru = storedBooru(query.booru); !booru.isEmpty())
        body.insert("booru", booru);
    if (query.blacklistOff)
        body.insert("blacklistOff", true);
    return body;
}

std::optional<QJsonObject> SelectionStore::importRequest(const QString &key,
                                                         const ImportAction &action,
                                                         const QString &timeZone) const
{
    const auto query = selectionQuery(key);
    if (!query)
        return std::nullopt;
    const bool album = action.destination == QLatin1String("album");
    if (album && action.albumId.isEmpty())
        return std::nullopt;
    QJsonObject body = selectionQueryBody(*query, excludedIds(key), timeZone);
    body.insert("operation", action.operation);
    body.insert("destination", action.destination);
    if (album)
        body.insert("albumId", action.albumId);
    return body;
}

std::optional<QJsonObject> SelectionStore::exportRequest(const QString &key,
                                                         const QStringList &explicitIds,
                                                         const QString &timeZone) const
{
    if (const auto query = selectionQuery(key))
        return selectionQueryBody(*query, excludedIds(key), timeZone);
    if (explicitIds.isEmpty())
        return std::nullopt;
    return QJsonObject{{"itemIds", toArray(explicitIds)}};
}

QJsonObject membershipPayload(const DragPost &post)
{
    if (!post.itemId.isEmpty() && post.mediaRef.isEmpty())
        return {{"itemId", post.itemId}};
    QJsonObject body{{"remoteId", post.remoteId},
                     {"tags", toArray(post.tags)},
                     {"width", post.width},
                     {"height", post.height}};
    if (!post.mediaRef.isEmpty())
        body.insert("mediaRef", post.mediaRef);
    if (!post.previewRef.isEmpty())
        body.insert("previewRef", post.previewRef);
    if (!post.rating.isEmpty())
        body.insert("rating", post.rating);
    if (post.score)
        body.insert("score", *post.score);
    if (post.fileSize)
        body.insert("fileSize", *post.fileSize);
    if (post.postedAt)
        body.insert("postedAt", *post.postedAt);
    return body;
}

AlbumPlan planAlbumChange(const QString &albumId, qsizetype postCount,
                          const QList<AlbumMembership> &memberships)
{
    AlbumPlan plan;
    if (postCount == 0)
        return plan;
    QStringList rows;
    QStringList distinct;
    for (const AlbumMembership &row : memberships) {
        if (row.albumId != albumId)
            continue;
        rows.append(row.itemId);
        if (!distinct.contains(row.itemId))
            distinct.append(row.itemId);
    }
    if (distinct.size() == postCount) {
        if (rows.isEmpty())
            return plan;
        plan.kind = AlbumPlan::Kind::Remove;
        plan.removeItemIds = rows;
        return plan;
    }
    plan.kind = AlbumPlan::Kind::Add;
    return plan;
}

QString membershipQuery(const DragPost &post)
{
    if (!post.itemId.isEmpty() && post.mediaRef.isEmpty())
        return QStringLiteral("itemId=") +
               QString::fromLatin1(QUrl::toPercentEncoding(post.itemId));
    if (!post.remoteId.isEmpty())
        return QStringLiteral("remoteId=") +
               QString::fromLatin1(QUrl::toPercentEncoding(post.remoteId));
    return {};
}

} // namespace panbooru::core
