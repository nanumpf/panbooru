#pragma once

#include <QDateTime>
#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

#include "core/quickalbum.h"
#include "core/selection.h"

/// QML face of the core selection store and the quick-album target state (ports of
/// `selection.svelte.ts` and `quick-album.svelte.ts`). Singleton `Selection`.
///
/// State lives per key (a view id or album id). Bind to `revision` (it changes on every state
/// change) so a binding re-evaluates:
///   readonly property bool on: Selection.revision >= 0 && Selection.isSelected(key, post.id)
///
/// Selection:  snapshot(key) -> {active, allQuery, excluded, count}; label(key) -> "All" | "3" |
/// "";
///   isSelected(key, id), selectedIds(key, orderedIds), exit(key), deselectAll(key),
///   selectLoaded(key, orderedIds, queryMap) (toggles whole-query selection), adoptLoaded(key,
///   orderedIds), forgetIds(key, ids), galleryClick(key, id, orderedIds, {shift, meta, ctrl}),
///   galleryTouch(key, id, orderedIds, longPress)
///   -> "open" | "select", carryDrag(key, id, orderedIds), selectionQuery(key) -> map or null,
///   excludedIds(key), importRequest(key, {operation, destination, albumId}) -> body or null,
///   exportRequest(key, explicitIds) -> body or null.
///   queryMap: {source, sourceAlbumId, query, rating[], media[], sort, seed, postedFrom, postedTo}.
/// Albums: planAlbumChange(albumId, postCount, memberships) -> {kind: noop|remove|add,
///   removeItemIds}; membershipPayload(dragPost), membershipQuery(dragPost). A dragPost is
///   {remoteId, tags, width, height, mediaRef, rating, score, fileSize, postedAt, itemId}.
/// Quick album: quickTarget(viewId) -> {id, name} or {}, setQuickTarget(viewId, id, name),
///   clearQuickTarget(viewId), quickAdvance (property, RW), quickHasUndo(), quickAfterAdd(albumId,
///   itemId), quickAfterRemove(albumId), quickTakeUndo() -> {albumId, itemId} or {}.
class SelectionController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Selection)
    QML_SINGLETON
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(int quickRevision READ quickRevision NOTIFY quickChanged)
    Q_PROPERTY(bool quickAdvance READ quickAdvance WRITE setQuickAdvance NOTIFY quickChanged)

public:
    explicit SelectionController(QObject *parent = nullptr);

    int revision() const { return m_revision; }
    int quickRevision() const { return m_quickRevision; }
    bool quickAdvance() const { return m_quick.advance(); }
    void setQuickAdvance(bool on);

    Q_INVOKABLE QVariantMap snapshot(const QString &key) const;
    Q_INVOKABLE QString label(const QString &key) const;
    Q_INVOKABLE bool isSelected(const QString &key, const QString &id) const;
    Q_INVOKABLE QStringList selectedIds(const QString &key, const QStringList &ordered) const;
    Q_INVOKABLE void exit(const QString &key);
    Q_INVOKABLE void deselectAll(const QString &key);
    Q_INVOKABLE void selectLoaded(const QString &key, const QStringList &ordered,
                                  const QVariantMap &query = {});
    Q_INVOKABLE void adoptLoaded(const QString &key, const QStringList &ordered);
    Q_INVOKABLE void forgetIds(const QString &key, const QStringList &ids);
    Q_INVOKABLE QString galleryClick(const QString &key, const QString &id,
                                     const QStringList &ordered, const QVariantMap &event);
    /// Phone layout: a tap is a plain click; a long-press is Ctrl (start a selection) when none is
    /// active and Shift (select a range) when one is. Returns "open" or "select".
    Q_INVOKABLE QString galleryTouch(const QString &key, const QString &id,
                                     const QStringList &orderedIds, bool longPress);
    Q_INVOKABLE QStringList carryDrag(const QString &key, const QString &id,
                                      const QStringList &ordered) const;
    /// What a gallery action key acts on (core/hovertarget): {kind: "post" | "selection" |
    /// "none", id}. `hoveredId` counts only when `pointerMoved` (since the last scroll).
    Q_INVOKABLE QVariantMap keyTarget(const QString &key, const QString &hoveredId,
                                      bool pointerMoved, const QString &focusedId) const;
    Q_INVOKABLE QVariant selectionQuery(const QString &key) const;
    Q_INVOKABLE QStringList excludedIds(const QString &key) const;
    Q_INVOKABLE QVariant importRequest(const QString &key, const QVariantMap &action) const;
    Q_INVOKABLE QVariant exportRequest(const QString &key, const QStringList &explicitIds) const;

    Q_INVOKABLE QVariantMap planAlbumChange(const QString &albumId, int postCount,
                                            const QVariantList &memberships) const;
    Q_INVOKABLE QVariantMap membershipPayload(const QVariantMap &post) const;
    Q_INVOKABLE QString membershipQuery(const QVariantMap &post) const;

    Q_INVOKABLE QVariantMap quickTarget(const QString &viewId) const;
    Q_INVOKABLE void setQuickTarget(const QString &viewId, const QString &id, const QString &name);
    Q_INVOKABLE void clearQuickTarget(const QString &viewId);
    Q_INVOKABLE bool quickHasUndo() const;
    Q_INVOKABLE void quickAfterAdd(const QString &albumId, const QString &itemId);
    Q_INVOKABLE void quickAfterRemove(const QString &albumId);
    Q_INVOKABLE QVariantMap quickTakeUndo();

signals:
    void changed();
    void quickChanged();

private:
    void touch();
    void saveTargets() const;

    panbooru::core::SelectionStore m_store;
    panbooru::core::QuickAlbumState m_quick;
    int m_revision = 0;
    int m_quickRevision = 0;
};
