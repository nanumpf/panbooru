#include "gallerytiles.h"

#include <QElapsedTimer>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>

#include <cstdlib>
#include <utility>

using panbooru::core::GalleryRow;

namespace
{
/// Time a frame may spend on tiles outside the view (at least one is made).
constexpr qint64 fillBudgetNs = 1'500'000;
/// Spare tiles kept; a drag of the size slider from large to small and back needs about as many.
constexpr qsizetype maxSpare = 200;

QString idOf(const QVariantMap &post)
{
    return post.value(QStringLiteral("id")).toString();
}
} // namespace

GalleryTiles::GalleryTiles(QQuickItem *parent) : QQuickItem(parent) {}

GalleryTiles::~GalleryTiles() = default; // the tiles are children

void GalleryTiles::setRows(JustifiedRowsModel *rows)
{
    if (rows == m_rows)
        return;
    if (m_rows)
        m_rows->disconnect(this);
    m_rows = rows;
    if (rows) {
        connect(rows, &JustifiedRowsModel::postsChanged, this, &GalleryTiles::postsChanged);
        connect(rows, &QAbstractItemModel::modelReset, this, &GalleryTiles::postsChanged);
        connect(rows, &QAbstractItemModel::dataChanged, this, &GalleryTiles::schedule);
        connect(rows, &QAbstractItemModel::rowsInserted, this, &GalleryTiles::schedule);
        connect(rows, &QAbstractItemModel::rowsRemoved, this, &GalleryTiles::schedule);
    }
    postsChanged();
    emit rowsChanged();
}

void GalleryTiles::setDelegate(QQmlComponent *delegate)
{
    if (delegate == m_delegate)
        return;
    m_delegate = delegate;
    for (const Tile &tile : std::as_const(m_live))
        tile.item->deleteLater();
    for (const Tile &tile : std::as_const(m_spare))
        tile.item->deleteLater();
    m_live.clear();
    m_spare.clear();
    schedule();
    emit delegateChanged();
}

void GalleryTiles::setViewTop(double top)
{
    if (top == m_viewTop)
        return;
    m_viewTop = top;
    schedule();
    emit viewTopChanged();
}

void GalleryTiles::setViewHeight(double height)
{
    if (height == m_viewHeight)
        return;
    m_viewHeight = height;
    schedule();
    emit viewHeightChanged();
}

void GalleryTiles::setCacheBuffer(double buffer)
{
    if (buffer == m_cacheBuffer)
        return;
    m_cacheBuffer = buffer;
    schedule();
    emit cacheBufferChanged();
}

void GalleryTiles::setSidePadding(double padding)
{
    if (padding == m_sidePadding)
        return;
    m_sidePadding = padding;
    schedule();
    emit sidePaddingChanged();
}

void GalleryTiles::postsChanged()
{
    m_postsChanged = true;
    schedule();
}

void GalleryTiles::schedule()
{
    // What changes while a layout runs (the scroll position that goes with it) is part of it.
    if (!m_placing)
        polish();
}

void GalleryTiles::requestLayout()
{
    m_layoutRequested = true;
    schedule();
}

void GalleryTiles::componentComplete()
{
    QQuickItem::componentComplete();
    schedule();
}

void GalleryTiles::updatePolish()
{
    layoutNow();
}

void GalleryTiles::layoutNow()
{
    if (m_placing || !isComponentComplete())
        return;
    m_placing = true;
    if (std::exchange(m_layoutRequested, false))
        emit layoutRequested();
    place();
    m_placing = false;
}

QQuickItem *GalleryTiles::tileFor(int index) const
{
    return m_live.value(index).item;
}

bool GalleryTiles::hasFocus(const QQuickItem *item) const
{
    const QQuickItem *focused = window() ? window()->activeFocusItem() : nullptr;
    return focused && (focused == item || item->isAncestorOf(focused));
}

void GalleryTiles::release(Tile tile)
{
    tile.item->setVisible(false);
    tile.item->setProperty("postIndex", -1);
    tile.index = -1;
    m_spare.append(tile);
    if (m_spare.size() > maxSpare)
        m_spare.takeFirst().item->deleteLater();
}

void GalleryTiles::rematch()
{
    // Another list: a post that is still in it keeps its tile, wherever it is now.
    const QHash<int, Tile> before = std::exchange(m_live, {});
    for (const Tile &tile : before) {
        const int index = m_rows ? m_rows->indexOfId(idOf(tile.post)) : -1;
        if (index < 0 || m_live.contains(index))
            release(tile);
        else
            m_live.insert(index, tile);
    }
}

bool GalleryTiles::make(const panbooru::core::GalleryTile &at)
{
    const int index = at.index;
    if (!m_spare.isEmpty()) {
        // The post's own last tile if it is there: it still has the thumbnail.
        const QString id = idOf(m_rows->thinPost(index));
        qsizetype from = 0;
        for (qsizetype i = m_spare.size() - 1; i > 0 && from == 0; --i)
            if (idOf(m_spare[i].post) == id)
                from = i;
        m_live.insert(index, m_spare.takeAt(from));
        return true;
    }
    QQmlContext *context = m_delegate->creationContext();
    if (!context)
        context = qmlContext(this);
    Tile tile;
    tile.post = m_rows->thinPost(index);
    tile.decode = m_rows->decodeSize(index, {at.width, at.height});
    tile.index = index;
    QObject *object = m_delegate->beginCreate(context);
    tile.item = qobject_cast<QQuickItem *>(object);
    if (!tile.item) {
        qWarning("GalleryTiles: %s", qPrintable(m_delegate->errorString()));
        if (object) {
            m_delegate->completeCreate();
            delete object;
        }
        return false;
    }
    QQmlEngine::setObjectOwnership(tile.item, QQmlEngine::CppOwnership);
    tile.item->setParent(this);
    tile.item->setParentItem(this);
    m_delegate->setInitialProperties(
        object, {{QStringLiteral("post"), m_rows->tilePost(index, tile.decode)}, {QStringLiteral("postIndex"), index}});
    m_delegate->completeCreate();
    m_live.insert(index, tile);
    return true;
}

void GalleryTiles::stack(int index)
{
    // Tab goes through the tiles in the order of the posts.
    QQuickItem *item = m_live.value(index).item;
    if (QQuickItem *before = tileFor(index - 1)) {
        item->stackAfter(before);
        return;
    }
    if (QQuickItem *after = tileFor(index + 1)) {
        item->stackBefore(after);
        return;
    }
    // The first tile of another part of the grid: next to the nearest one there is.
    int nearest = -1;
    for (auto it = m_live.cbegin(); it != m_live.cend(); ++it)
        if (it.key() != index && (nearest < 0 || std::abs(it.key() - index) < std::abs(nearest - index)))
            nearest = it.key();
    if (nearest >= 0 && nearest < index)
        item->stackAfter(tileFor(nearest));
    else if (nearest >= 0)
        item->stackBefore(tileFor(nearest));
}

void GalleryTiles::show(const panbooru::core::GalleryTile &at, double y)
{
    const int index = at.index;
    Tile &tile = m_live[index];
    tile.item->setPosition(QPointF(m_sidePadding + at.x, y));
    tile.item->setSize(QSizeF(at.width, at.height));
    const QVariantMap &post = m_rows->thinPost(index);
    const QSizeF decode = m_rows->decodeSize(index, {at.width, at.height});
    if (tile.decode != decode || tile.post != post) {
        tile.post = post;
        tile.decode = decode;
        tile.item->setProperty("post", m_rows->tilePost(index, decode));
    }
    if (tile.index != index) {
        tile.index = index;
        tile.item->setProperty("postIndex", index);
    }
    tile.item->setVisible(true);
}

void GalleryTiles::place()
{
    if (std::exchange(m_postsChanged, false))
        rematch();
    if (!m_rows || !m_delegate || m_rows->rowCount() == 0 || m_viewHeight <= 0)
        return;

    const auto &layout = m_rows->layout();
    const QList<GalleryRow> &rows = layout.rows();
    const int firstRow = layout.rowAt(m_viewTop);
    const int lastRow = layout.rowAt(m_viewTop + m_viewHeight);
    const int firstNear = layout.rowAt(m_viewTop - m_cacheBuffer);
    const int lastNear = layout.rowAt(m_viewTop + m_viewHeight + m_cacheBuffer);
    const int begin = rows[firstNear].firstIndex;
    const int end = rows[lastNear].firstIndex + rows[lastNear].count;

    // Tiles out of reach first: the posts that come into view take them. The focused one stays,
    // so the keyboard does not lose its place.
    QList<int> kept;
    for (auto it = m_live.begin(); it != m_live.end();) {
        if (it.key() >= begin && it.key() < end) {
            ++it;
        } else if (hasFocus(it->item)) {
            kept.append(it.key());
            ++it;
        } else {
            release(*it);
            it = m_live.erase(it);
        }
    }

    const auto placeRow = [&](int r, bool create) {
        for (const auto &at : layout.tiles(r)) {
            const bool added = !m_live.contains(at.index);
            if (added && (!create || !make(at)))
                continue;
            show(at, rows[r].y);
            if (added)
                stack(at.index);
        }
    };
    for (int r = firstRow; r <= lastRow; ++r)
        placeRow(r, true);

    // Then outwards from the view, new tiles only while there is time for them.
    QElapsedTimer timer;
    timer.start();
    bool create = true;
    for (int below = lastRow + 1, above = firstRow - 1; below <= lastNear || above >= firstNear;
         ++below, --above) {
        for (const int r : {below, above}) {
            if (r < firstNear || r > lastNear)
                continue;
            placeRow(r, create);
            create = create && timer.nsecsElapsed() < fillBudgetNs;
        }
    }
    for (const int index : std::as_const(kept))
        show(layout.tileAt(index), rows[layout.rowForIndex(index)].y);
    if (!create && !m_fillScheduled) {
        // The rest with the next frame: polishing again here would run in this one.
        m_fillScheduled = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_fillScheduled = false;
                schedule();
            },
            Qt::QueuedConnection);
    }
}
