#pragma once

#include "justifiedrowsmodel.h"

#include <QHash>
#include <QPointer>
#include <QQmlComponent>
#include <QQuickItem>

/// The tiles of a justified gallery (Gallery.qml): one item per post in and around the visible
/// part, placed from `rows`. Put it in a Flickable's content.
///
/// A tile belongs to its post, not to a place in the grid: a new width or row height only moves
/// and resizes the tiles there are, however many rows the posts above them gain or lose. Only
/// posts that come into view get a tile, a spare one where there is one.
///
///   Flickable {
///       id: flick
///       contentHeight: tiles.y + rowsModel.totalHeight
///       GalleryTiles {
///           id: tiles
///           width: flick.width; rows: rowsModel
///           viewTop: flick.contentY - y; viewHeight: flick.height
///           delegate: Tile {}         // has `post` (var) and `postIndex` (int)
///       }
///   }
///
/// Layout runs once per frame, before it is drawn (updatePolish), whatever asked for it and how
/// often. Tiles in view are always complete; those in the `cacheBuffer` around it are made a few
/// per frame, so a step that needs many does not hold up the frame.
///
/// Properties
///   rows         the JustifiedRowsModel. delegate: the tile; gets `post` (the model's thin tile
///                post) and `postIndex` (-1 while spare), and its position and size.
///   viewTop, viewHeight   the visible part, in this item's coordinates.
///   cacheBuffer  px above and below it that have tiles too. sidePadding: x of the first column.
/// Methods
///   requestLayout()  emits `layoutRequested` before the next frame's layout: change the model's
///                    geometry (and scroll to match) there, once for all the changes in between.
///   layoutNow()      does the layout at once, for code that needs the result.
///   tileFor(index)   the post's tile, null when it has none.
class GalleryTiles : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(JustifiedRowsModel *rows READ rows WRITE setRows NOTIFY rowsChanged)
    Q_PROPERTY(QQmlComponent *delegate READ delegate WRITE setDelegate NOTIFY delegateChanged)
    Q_PROPERTY(double viewTop READ viewTop WRITE setViewTop NOTIFY viewTopChanged)
    Q_PROPERTY(double viewHeight READ viewHeight WRITE setViewHeight NOTIFY viewHeightChanged)
    Q_PROPERTY(double cacheBuffer READ cacheBuffer WRITE setCacheBuffer NOTIFY cacheBufferChanged)
    Q_PROPERTY(double sidePadding READ sidePadding WRITE setSidePadding NOTIFY sidePaddingChanged)

public:
    explicit GalleryTiles(QQuickItem *parent = nullptr);
    ~GalleryTiles() override;

    JustifiedRowsModel *rows() const { return m_rows; }
    void setRows(JustifiedRowsModel *rows);
    QQmlComponent *delegate() const { return m_delegate; }
    void setDelegate(QQmlComponent *delegate);
    double viewTop() const { return m_viewTop; }
    void setViewTop(double top);
    double viewHeight() const { return m_viewHeight; }
    void setViewHeight(double height);
    double cacheBuffer() const { return m_cacheBuffer; }
    void setCacheBuffer(double buffer);
    double sidePadding() const { return m_sidePadding; }
    void setSidePadding(double padding);

    Q_INVOKABLE void requestLayout();
    Q_INVOKABLE void layoutNow();
    Q_INVOKABLE QQuickItem *tileFor(int index) const;

signals:
    void rowsChanged();
    void delegateChanged();
    void viewTopChanged();
    void viewHeightChanged();
    void cacheBufferChanged();
    void sidePaddingChanged();
    void layoutRequested();

protected:
    void updatePolish() override;
    void componentComplete() override;

private:
    struct Tile
    {
        QQuickItem *item = nullptr;
        QVariantMap post; ///< the thin post it shows
        QSizeF decode;    ///< and the decode size it was told
        int index = -1;   ///< the `postIndex` it was told
    };

    void postsChanged();
    void schedule();
    void place();
    void rematch();
    void release(Tile tile);
    bool make(const panbooru::core::GalleryTile &at);
    void show(const panbooru::core::GalleryTile &at, double y);
    void stack(int index);
    bool hasFocus(const QQuickItem *item) const;

    QPointer<JustifiedRowsModel> m_rows;
    QPointer<QQmlComponent> m_delegate;
    QHash<int, Tile> m_live; ///< by post index
    QList<Tile> m_spare;     ///< hidden, longest unused first
    double m_viewTop = 0;
    double m_viewHeight = 0;
    double m_cacheBuffer = 900;
    double m_sidePadding = 0;
    bool m_layoutRequested = false;
    bool m_postsChanged = false;
    bool m_placing = false;
    bool m_fillScheduled = false;
};
