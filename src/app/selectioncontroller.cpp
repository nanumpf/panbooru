#include "selectioncontroller.h"

#include "core/hovertarget.h"
#include "core/posteddate.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>

using namespace panbooru::core;

namespace
{

SelectionQuery queryFrom(const QVariantMap &map)
{
    SelectionQuery query;
    query.source = selectionSourceFromName(map.value("source").toString());
    query.sourceAlbumId = map.value("sourceAlbumId").toString();
    query.query = map.value("query").toString();
    query.rating = map.value("rating").toStringList();
    query.media = map.value("media").toStringList();
    query.sort = map.value("sort").toString();
    query.seed = map.value("seed").toDouble();
    query.postedFrom = map.value("postedFrom").toString();
    query.postedTo = map.value("postedTo").toString();
    query.booru = booruOrGelbooru(map.value("booru").toString());
    query.multi = map.value("multi").toBool();
    query.blacklistOff = map.value("blacklistOff").toBool();
    return query;
}

QVariantMap queryToMap(const SelectionQuery &query)
{
    return {{"source", selectionSourceName(query.source)},
            {"sourceAlbumId", query.sourceAlbumId},
            {"query", query.query},
            {"rating", query.rating},
            {"media", query.media},
            {"sort", query.sort},
            {"seed", query.seed},
            {"postedFrom", query.postedFrom},
            {"postedTo", query.postedTo},
            {"booru", query.booru}};
}

DragPost dragFrom(const QVariantMap &map)
{
    DragPost post;
    post.remoteId = map.value("remoteId").toString();
    post.tags = map.value("tags").toStringList();
    post.width = map.value("width").toDouble();
    post.height = map.value("height").toDouble();
    post.mediaRef = map.value("mediaRef").toString();
    post.previewRef = map.value("previewRef").toString();
    post.rating = map.value("rating").toString();
    if (map.value("score").isValid() && !map.value("score").isNull())
        post.score = map.value("score").toDouble();
    if (map.value("fileSize").isValid() && !map.value("fileSize").isNull())
        post.fileSize = map.value("fileSize").toDouble();
    if (map.value("postedAt").isValid() && !map.value("postedAt").isNull())
        post.postedAt = map.value("postedAt").toDouble();
    post.itemId = map.value("itemId").toString();
    return post;
}

QString clientZone()
{
    return QString::fromUtf8(QTimeZone::systemTimeZoneId());
}

} // namespace

SelectionController::SelectionController(QObject *parent) : QObject(parent)
{
    QSettings settings;
    const auto doc = QJsonDocument::fromJson(settings.value("quick/albums").toByteArray());
    QJsonValue value = doc.isObject() ? QJsonValue(doc.object()) : QJsonValue();
    m_quick.setTargets(readQuickTargets(value));
    m_quick.setAdvance(settings.value("quick/advance", true).toBool());
}

void SelectionController::touch()
{
    ++m_revision;
    emit changed();
}

void SelectionController::setQuickAdvance(bool on)
{
    if (on == m_quick.advance())
        return;
    m_quick.setAdvance(on);
    QSettings().setValue("quick/advance", on);
    ++m_quickRevision;
    emit quickChanged();
}

void SelectionController::saveTargets() const
{
    const QJsonValue value = quickTargetsToJson(m_quick.targets());
    QSettings().setValue("quick/albums",
                         QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
}

QVariantMap SelectionController::snapshot(const QString &key) const
{
    const SelectionSnapshot s = m_store.snapshot(key);
    return {{"active", s.active},
            {"allQuery", s.allQuery},
            {"excluded", s.excluded},
            {"count", s.count}};
}

QString SelectionController::label(const QString &key) const
{
    const QString label = m_store.label(key);
    return label.isNull() ? QString() : label;
}

bool SelectionController::isSelected(const QString &key, const QString &id) const
{
    return m_store.isSelected(key, id);
}

QStringList SelectionController::selectedIds(const QString &key, const QStringList &ordered) const
{
    return m_store.selectedIds(key, ordered);
}

void SelectionController::exit(const QString &key)
{
    m_store.exit(key);
    touch();
}

void SelectionController::deselectAll(const QString &key)
{
    m_store.deselectAll(key);
    touch();
}

void SelectionController::selectLoaded(const QString &key, const QStringList &ordered,
                                       const QVariantMap &query)
{
    if (query.isEmpty())
        m_store.selectLoaded(key, ordered);
    else
        m_store.selectLoaded(key, ordered, queryFrom(query));
    touch();
}

void SelectionController::adoptLoaded(const QString &key, const QStringList &ordered)
{
    m_store.adoptLoaded(key, ordered);
    touch();
}

void SelectionController::forgetIds(const QString &key, const QStringList &ids)
{
    m_store.forgetIds(key, ids);
    touch();
}

QString SelectionController::galleryClick(const QString &key, const QString &id,
                                          const QStringList &ordered, const QVariantMap &event)
{
    ClickEvent click;
    click.shift = event.value("shift").toBool();
    click.meta = event.value("meta").toBool();
    click.ctrl = event.value("ctrl").toBool();
    const ClickResult result = m_store.galleryClick(key, id, ordered, click);
    touch();
    return result == ClickResult::Open ? QStringLiteral("open") : QStringLiteral("select");
}

QString SelectionController::galleryTouch(const QString &key, const QString &id,
                                          const QStringList &ordered, bool longPress)
{
    QVariantMap event;
    if (longPress)
        event.insert(m_store.snapshot(key).active ? QStringLiteral("shift") : QStringLiteral("ctrl"), true);
    return galleryClick(key, id, ordered, event);
}

QStringList SelectionController::carryDrag(const QString &key, const QString &id,
                                           const QStringList &ordered) const
{
    return m_store.carryDrag(key, id, ordered);
}

QVariantMap SelectionController::keyTarget(const QString &key, const QString &hoveredId,
                                           bool pointerMoved, const QString &focusedId) const
{
    const SelectionSnapshot s = m_store.snapshot(key);
    const KeyTarget target = resolveKeyTarget(
        {hoveredId, pointerMoved, focusedId, s.active && (s.allQuery || s.count > 0)},
        [&](const QString &id) { return m_store.isSelected(key, id); });
    switch (target.kind) {
    case KeyTargetKind::Post:
        return {{"kind", "post"}, {"id", target.id}};
    case KeyTargetKind::Selection:
        return {{"kind", "selection"}, {"id", QString()}};
    case KeyTargetKind::None:
        break;
    }
    return {{"kind", "none"}, {"id", QString()}};
}

QVariant SelectionController::selectionQuery(const QString &key) const
{
    const auto query = m_store.selectionQuery(key);
    return query ? QVariant(queryToMap(*query)) : QVariant();
}

QStringList SelectionController::excludedIds(const QString &key) const
{
    return m_store.excludedIds(key);
}

QVariant SelectionController::importRequest(const QString &key, const QVariantMap &action) const
{
    ImportAction a;
    a.operation = action.value("operation").toString();
    a.destination = action.value("destination").toString();
    a.albumId = action.value("albumId").toString();
    const auto body = m_store.importRequest(key, a, clientZone());
    return body ? QVariant(body->toVariantMap()) : QVariant();
}

QVariant SelectionController::exportRequest(const QString &key, const QStringList &ids) const
{
    const auto body = m_store.exportRequest(key, ids, clientZone());
    return body ? QVariant(body->toVariantMap()) : QVariant();
}

QVariantMap SelectionController::planAlbumChange(const QString &albumId, int postCount,
                                                 const QVariantList &memberships) const
{
    QList<AlbumMembership> rows;
    for (const QVariant &v : memberships) {
        const QVariantMap m = v.toMap();
        rows.push_back({m.value("albumId").toString(), m.value("itemId").toString()});
    }
    const AlbumPlan plan = panbooru::core::planAlbumChange(albumId, postCount, rows);
    QString kind = QStringLiteral("noop");
    if (plan.kind == AlbumPlan::Kind::Add)
        kind = QStringLiteral("add");
    else if (plan.kind == AlbumPlan::Kind::Remove)
        kind = QStringLiteral("remove");
    return {{"kind", kind}, {"removeItemIds", plan.removeItemIds}};
}

QVariantMap SelectionController::membershipPayload(const QVariantMap &post) const
{
    return panbooru::core::membershipPayload(dragFrom(post)).toVariantMap();
}

QString SelectionController::membershipQuery(const QVariantMap &post) const
{
    return panbooru::core::membershipQuery(dragFrom(post));
}

QVariantMap SelectionController::quickTarget(const QString &viewId) const
{
    const auto target = m_quick.target(viewId);
    if (!target)
        return {};
    return {{"id", target->id}, {"name", target->name}};
}

void SelectionController::setQuickTarget(const QString &viewId, const QString &id,
                                         const QString &name)
{
    m_quick.setTarget(viewId, QuickAlbum{id, name});
    saveTargets();
    ++m_quickRevision;
    emit quickChanged();
}

void SelectionController::clearQuickTarget(const QString &viewId)
{
    m_quick.setTarget(viewId, std::nullopt);
    saveTargets();
    ++m_quickRevision;
    emit quickChanged();
}

bool SelectionController::quickHasUndo() const
{
    return m_quick.hasUndo(QDateTime::currentMSecsSinceEpoch());
}

void SelectionController::quickAfterAdd(const QString &albumId, const QString &itemId)
{
    m_quick.afterAdd(albumId, itemId.isEmpty() ? std::nullopt : std::optional<QString>(itemId),
                     QDateTime::currentMSecsSinceEpoch());
}

void SelectionController::quickAfterRemove(const QString &albumId)
{
    m_quick.afterRemove(albumId);
}

QVariantMap SelectionController::quickTakeUndo()
{
    const auto pending = m_quick.takeUndo(QDateTime::currentMSecsSinceEpoch());
    if (!pending)
        return {};
    return {{"albumId", pending->albumId}, {"itemId", pending->itemId}};
}
