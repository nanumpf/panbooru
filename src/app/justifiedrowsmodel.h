#pragma once

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QSizeF>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

#include "core/galleryLayout.h"

/// Gallery layout as a list of justified rows. Feed it posts and a width; a `ListView` of row
/// delegates virtualizes naturally, with tiles positioned inside each row.
///
///   JustifiedRowsModel {
///       id: rows
///       containerWidth: Math.max(width, 320)   // clamped to >= 320 like the web client
///       targetHeight: 190                      // row height; the last row keeps it
///   }
///   ListView {
///       model: rows
///       delegate: Item {
///           y/height: from model.rowHeight; tiles via model.tiles
///           Repeater { model: tiles
///               Tile { x: modelData.x; width: modelData.width; height: modelData.height
///                      post: rows.postAt(modelData.index) } }
///       }
///   }
///
/// Properties
///   posts            QVariantList of {id, width, height, ...}. Assigning replaces everything
///                    (use `setPosts`/binding for a new search); extra fields are kept for
///                    `postAt`. Use `appendPosts` for infinite scroll.
///   containerWidth   layout width in px (values below 320 are raised to 320).
///   targetHeight     row height in px.
///   anchorInset      px below the viewport top where the scroll anchor line sits (default 8).
///   count            number of rows. postCount: number of posts. totalHeight: content height.
///   rowGap           gap between tiles and rows (4).
/// Roles (per row)
///   rowIndex, rowY (top in content px), rowHeight, firstIndex (post index of the first tile),
///   tiles (list of {index, id, x, width, height, post}; x is relative to the row; `post` is
///   the thin tile post below).
/// Thin tile post: {id, actId, remoteId, copies, kind, mediaType, mediaRef, previewRef, label (first 8 tags),
///   betterThumb (updatePosts)}, only the keys the post has, plus decodeWidth/decodeHeight: the
///   size (logical px) to decode the thumbnail at. A post keeps it while its tile only changes a
///   little, in whichever row it sits, so a resize finds the thumbnail in the image cache. Enough to draw a tile and look up its favorite, selection and
///   album state; anything that acts on the post (favorite, album, drag) takes `postAt(index)`.
/// maxTilesPerRow: the most tiles any row has had; it only grows, so row delegates can keep that
///   many tile items and a reused row keeps its tiles.
/// Methods
///   setPosts(list), appendPosts(list), clear(), setGeometry(width, targetHeight) (one reset)
///   updatePosts(list) -> replaces the posts with these ids in place; unknown ids are ignored. No
///       reset and no new layout. The tile keeps the thumbnail it shows (the thin post's
///       mediaRef and previewRef): a new copy is the same file, which need not load again. When the
///       new copy's refs differ, the thin post has `betterThumb: true`.
///   useBetterThumb(id) -> the thumbnail shown failed: the tile takes the refs of the post's newest
///       copy. Nothing happens when it has them already.
///   postAt(index) -> the original post map ({} if out of range); indexOfId(id) -> index or -1
///   rowForIndex(i) -> row or -1;  indexAt(x, y) -> post index at content position or -1
///   anchorFor(contentY) -> {id, offset} ({id: ""} when none): the first tile whose bottom is
///       below contentY + anchorInset and where its top sits relative to that line.
///   contentYForAnchor(id, offset) -> contentY that restores the anchor, NaN if id unknown.
///   centeredContentY(id, contentY, viewHeight, topInset) -> contentY that centers the row
///       of `id` below `topInset`, NaN if unknown (use when following the viewer's post).
/// Anchoring recipe: before changing width/target/thumbnail size call `anchorFor(flick.contentY)`,
/// change the model, then set `flick.contentY = contentYForAnchor(anchor.id, anchor.offset)`.
/// Width or size changes keep the rows that stay (dataChanged) and insert or remove rows at the end
/// only, so a view keeps its delegates; new posts (`posts`) reset the model; appends keep
/// delegates of earlier rows.
class JustifiedRowsModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList posts READ posts WRITE setPosts NOTIFY postsChanged)
    Q_PROPERTY(double containerWidth READ containerWidth WRITE setContainerWidth NOTIFY
                   containerWidthChanged)
    Q_PROPERTY(
        double targetHeight READ targetHeight WRITE setTargetHeight NOTIFY targetHeightChanged)
    Q_PROPERTY(double anchorInset READ anchorInset WRITE setAnchorInset NOTIFY anchorInsetChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int postCount READ postCount NOTIFY postsChanged)
    Q_PROPERTY(double totalHeight READ totalHeight NOTIFY totalHeightChanged)
    Q_PROPERTY(double rowGap READ rowGap CONSTANT)
    Q_PROPERTY(int maxTilesPerRow READ maxTilesPerRow NOTIFY maxTilesPerRowChanged)

public:
    enum Roles {
        RowIndexRole = Qt::UserRole + 1,
        RowYRole,
        RowHeightRole,
        FirstIndexRole,
        TilesRole,
    };

    explicit JustifiedRowsModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QVariantList posts() const { return m_posts; }
    void setPosts(const QVariantList &posts);
    double containerWidth() const { return m_layout.containerWidth(); }
    void setContainerWidth(double width);
    double targetHeight() const { return m_layout.targetHeight(); }
    void setTargetHeight(double height);
    double anchorInset() const { return m_anchorInset; }
    void setAnchorInset(double inset);
    int postCount() const { return int(m_posts.size()); }
    double totalHeight() const { return m_layout.totalHeight(); }
    double rowGap() const { return panbooru::core::thumbnailGap; }
    int maxTilesPerRow() const { return m_maxTilesPerRow; }

    Q_INVOKABLE void appendPosts(const QVariantList &posts);
    Q_INVOKABLE void updatePosts(const QVariantList &posts);
    Q_INVOKABLE void useBetterThumb(const QString &id);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void setGeometry(double width, double targetHeight);
    Q_INVOKABLE QVariantMap postAt(int index) const;
    Q_INVOKABLE int indexOfId(const QString &id) const;
    Q_INVOKABLE int rowForIndex(int index) const;
    Q_INVOKABLE int indexAt(double x, double y) const;
    Q_INVOKABLE QVariantMap anchorFor(double contentY) const;
    Q_INVOKABLE double contentYForAnchor(const QString &id, double offset) const;
    Q_INVOKABLE double centeredContentY(const QString &id, double contentY, double viewHeight,
                                        double topInset) const;

signals:
    void postsChanged();
    void containerWidthChanged();
    void targetHeightChanged();
    void anchorInsetChanged();
    void countChanged();
    void totalHeightChanged();
    void maxTilesPerRowChanged();

private:
    static QList<panbooru::core::GalleryPost> convert(const QVariantList &posts);
    static QVariantMap thin(const QVariantMap &post);
    void relayout(const std::function<bool()> &change);
    void reflow(const std::function<bool()> &change);
    void growTilePool();
    void updateDecodeSizes(int fromRow);

    panbooru::core::GalleryLayout m_layout;
    QVariantList m_posts;
    QList<QVariantMap> m_thin; ///< thin tile post per post, parallel to m_posts
    QList<QSizeF> m_decode;    ///< thumbnail decode size per post (logical px), parallel too
    int m_maxTilesPerRow = 0;
    int m_rowCount = 0;
    double m_anchorInset = panbooru::core::GalleryLayout::defaultAnchorInset;
};
