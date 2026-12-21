#include "justifiedrowsmodel.h"

#include <QSet>

#include <cmath>

using panbooru::core::GalleryPost;
using panbooru::core::GalleryRow;

JustifiedRowsModel::JustifiedRowsModel(QObject *parent) : QAbstractListModel(parent) {}

int JustifiedRowsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rowCount;
}

QHash<int, QByteArray> JustifiedRowsModel::roleNames() const
{
    return {
        {RowIndexRole, "rowIndex"},     {RowYRole, "rowY"},   {RowHeightRole, "rowHeight"},
        {FirstIndexRole, "firstIndex"}, {TilesRole, "tiles"},
    };
}

QVariant JustifiedRowsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_layout.rowCount())
        return {};
    const GalleryRow &row = m_layout.rows()[index.row()];
    switch (role) {
    case RowIndexRole:
        return index.row();
    case RowYRole:
        return row.y;
    case RowHeightRole:
        return row.height;
    case FirstIndexRole:
        return row.firstIndex;
    case TilesRole: {
        QVariantList tiles;
        tiles.reserve(row.tiles.size());
        for (const auto &tile : row.tiles) {
            const bool known = tile.index >= 0 && tile.index < m_thin.size();
            QVariantMap post = known ? m_thin[tile.index] : QVariantMap();
            // In the post, so a tile that gets another post gets its size in the same change.
            if (known && tile.index < m_decode.size()) {
                post.insert(QStringLiteral("decodeWidth"), m_decode[tile.index].width());
                post.insert(QStringLiteral("decodeHeight"), m_decode[tile.index].height());
            }
            tiles.append(QVariantMap{{"index", tile.index},
                                     {"id", tile.id},
                                     {"x", tile.x},
                                     {"width", tile.width},
                                     {"height", tile.height},
                                     {"post", post}});
        }
        return tiles;
    }
    default:
        return {};
    }
}

QList<GalleryPost> JustifiedRowsModel::convert(const QVariantList &posts)
{
    QList<GalleryPost> out;
    out.reserve(posts.size());
    for (const QVariant &value : posts) {
        const QVariantMap post = value.toMap();
        out.push_back({post.value("id").toString(), post.value("width").toDouble(),
                    post.value("height").toDouble()});
    }
    return out;
}

QVariantMap JustifiedRowsModel::thin(const QVariantMap &post)
{
    QVariantMap out;
    for (const char *key : {"id", "actId", "remoteId", "copies", "kind", "mediaType", "mediaRef",
                            "previewRef"}) {
        const auto it = post.constFind(QLatin1String(key));
        if (it != post.constEnd())
            out.insert(QLatin1String(key), *it);
    }
    const QVariantList tags = post.value(QStringLiteral("tags")).toList();
    QStringList label;
    for (qsizetype i = 0; i < tags.size() && i < 8; ++i)
        label.append(tags[i].toString());
    out.insert(QStringLiteral("label"), label.join(QLatin1Char(' ')));
    return out;
}

void JustifiedRowsModel::updateDecodeSizes(int fromRow)
{
    // Room for a tile that grows a little before its thumbnail has to be decoded again, and how
    // far it may shrink before a smaller decode is worth it.
    constexpr double headroom = 1.15;
    constexpr double shrinkBelow = 0.6;
    constexpr double step = 32;
    m_decode.resize(m_posts.size());
    const auto &rows = m_layout.rows();
    for (qsizetype r = std::max(0, fromRow); r < rows.size(); ++r) {
        for (const auto &tile : rows[r].tiles) {
            if (tile.index < 0 || tile.index >= m_decode.size())
                continue;
            QSizeF &decode = m_decode[tile.index];
            const bool fits = tile.width <= decode.width() && tile.height <= decode.height();
            const bool tooBig = tile.width * headroom < decode.width() * shrinkBelow &&
                                tile.height * headroom < decode.height() * shrinkBelow;
            if (fits && !tooBig)
                continue;
            decode = QSizeF(std::ceil(tile.width * headroom / step) * step,
                            std::ceil(tile.height * headroom / step) * step);
        }
    }
}

void JustifiedRowsModel::growTilePool()
{
    int most = m_maxTilesPerRow;
    for (const GalleryRow &row : m_layout.rows())
        most = std::max(most, int(row.tiles.size()));
    if (most == m_maxTilesPerRow)
        return;
    m_maxTilesPerRow = most;
    emit maxTilesPerRowChanged();
}

void JustifiedRowsModel::relayout(const std::function<bool()> &change)
{
    const double heightBefore = m_layout.totalHeight();
    const int rowsBefore = m_rowCount;
    beginResetModel();
    const bool changed = change();
    m_rowCount = int(m_layout.rowCount());
    updateDecodeSizes(0);
    endResetModel();
    growTilePool();
    if (!changed)
        return;
    if (rowsBefore != m_rowCount)
        emit countChanged();
    if (heightBefore != m_layout.totalHeight())
        emit totalHeightChanged();
}

void JustifiedRowsModel::reflow(const std::function<bool()> &change)
{
    const double heightBefore = m_layout.totalHeight();
    const int rowsBefore = m_rowCount;
    if (!change())
        return;
    updateDecodeSizes(0);
    // The same posts in new rows: rows that still exist change in place, so the view keeps their
    // delegates and tiles; only the rows past the end come or go.
    const int rowsAfter = int(m_layout.rowCount());
    if (rowsAfter < rowsBefore) {
        beginRemoveRows({}, rowsAfter, rowsBefore - 1);
        m_rowCount = rowsAfter;
        endRemoveRows();
    }
    growTilePool();
    const int kept = std::min(rowsBefore, rowsAfter);
    if (kept > 0)
        emit dataChanged(index(0), index(kept - 1));
    if (rowsAfter > rowsBefore) {
        beginInsertRows({}, rowsBefore, rowsAfter - 1);
        m_rowCount = rowsAfter;
        endInsertRows();
    }
    if (rowsBefore != m_rowCount)
        emit countChanged();
    if (heightBefore != m_layout.totalHeight())
        emit totalHeightChanged();
}

void JustifiedRowsModel::setPosts(const QVariantList &posts)
{
    relayout([&] {
        m_posts = posts;
        m_decode.clear();
        m_thin.clear();
        m_thin.reserve(posts.size());
        for (const QVariant &post : posts)
            m_thin.append(thin(post.toMap()));
        m_layout.setPosts(convert(posts));
        return true;
    });
    emit postsChanged();
}

void JustifiedRowsModel::clear()
{
    if (m_posts.isEmpty())
        return;
    relayout([&] {
        m_posts.clear();
        m_decode.clear();
        m_thin.clear();
        m_layout.clear();
        return true;
    });
    emit postsChanged();
}

void JustifiedRowsModel::setContainerWidth(double width)
{
    const double before = m_layout.containerWidth();
    // The reset only happens when the clamped width actually differs.
    if (std::max(width, panbooru::core::GalleryLayout::minContainerWidth) == before)
        return;
    reflow([&] { return m_layout.setContainerWidth(width); });
    emit containerWidthChanged();
}

void JustifiedRowsModel::setTargetHeight(double height)
{
    if (height == m_layout.targetHeight())
        return;
    reflow([&] { return m_layout.setTargetHeight(height); });
    emit targetHeightChanged();
}

void JustifiedRowsModel::setGeometry(double width, double targetHeight)
{
    const bool widthChanges =
        std::max(width, panbooru::core::GalleryLayout::minContainerWidth) != containerWidth();
    const bool heightChanges = targetHeight != m_layout.targetHeight();
    if (!widthChanges && !heightChanges)
        return;
    reflow([&] {
        const bool a = m_layout.setContainerWidth(width);
        const bool b = m_layout.setTargetHeight(targetHeight);
        return a || b;
    });
    if (widthChanges)
        emit containerWidthChanged();
    if (heightChanges)
        emit targetHeightChanged();
}

void JustifiedRowsModel::setAnchorInset(double inset)
{
    if (inset == m_anchorInset)
        return;
    m_anchorInset = inset;
    emit anchorInsetChanged();
}

void JustifiedRowsModel::appendPosts(const QVariantList &posts)
{
    if (posts.isEmpty())
        return;
    const int rowsBefore = m_rowCount;
    const double heightBefore = m_layout.totalHeight();
    m_posts.append(posts);
    for (const QVariant &post : posts)
        m_thin.append(thin(post.toMap()));
    const int firstChanged = m_layout.append(convert(posts));
    updateDecodeSizes(firstChanged);
    growTilePool();
    const int rowsAfter = int(m_layout.rowCount());
    if (rowsAfter > rowsBefore) {
        beginInsertRows({}, rowsBefore, rowsAfter - 1);
        m_rowCount = rowsAfter;
        endInsertRows();
    }
    // The previous last row may have absorbed new tiles; earlier rows are untouched.
    if (firstChanged < rowsBefore)
        emit dataChanged(index(firstChanged), index(rowsBefore - 1));
    if (rowsAfter != rowsBefore)
        emit countChanged();
    if (heightBefore != m_layout.totalHeight())
        emit totalHeightChanged();
    emit postsChanged();
}

void JustifiedRowsModel::updatePosts(const QVariantList &posts)
{
    QSet<int> rows;
    bool any = false;
    for (const QVariant &value : posts) {
        const QVariantMap post = value.toMap();
        const int at = indexOfId(post.value("id").toString());
        if (at < 0)
            continue;
        any = true;
        m_posts[at] = post;
        QVariantMap next = thin(post);
        bool better = false;
        for (const char *key : {"mediaRef", "previewRef"}) {
            const QVariant drawn = m_thin[at].value(QLatin1String(key));
            better = better || next.value(QLatin1String(key)) != drawn;
            if (drawn.isValid())
                next.insert(QLatin1String(key), drawn);
            else
                next.remove(QLatin1String(key));
        }
        if (better)
            next.insert(QStringLiteral("betterThumb"), true);
        if (next == m_thin[at])
            continue;
        m_thin[at] = next;
        rows.insert(rowForIndex(at));
    }
    for (const int row : std::as_const(rows))
        emit dataChanged(index(row), index(row), {TilesRole});
    if (any)
        emit postsChanged();
}

void JustifiedRowsModel::useBetterThumb(const QString &id)
{
    const int at = indexOfId(id);
    if (at < 0 || !m_thin[at].contains(QStringLiteral("betterThumb")))
        return;
    m_thin[at] = thin(m_posts[at].toMap());
    const QModelIndex row = index(rowForIndex(at));
    emit dataChanged(row, row, {TilesRole});
}

QVariantMap JustifiedRowsModel::postAt(int index) const
{
    if (index < 0 || index >= m_posts.size())
        return {};
    return m_posts[index].toMap();
}

int JustifiedRowsModel::indexOfId(const QString &id) const
{
    return m_layout.indexOfId(id);
}

int JustifiedRowsModel::rowForIndex(int index) const
{
    return m_layout.rowForIndex(index);
}

int JustifiedRowsModel::indexAt(double x, double y) const
{
    return m_layout.indexAt(x, y);
}

QVariantMap JustifiedRowsModel::anchorFor(double contentY) const
{
    const auto anchor = m_layout.anchorFor(contentY, m_anchorInset);
    return {{"id", anchor.id}, {"offset", anchor.offset}};
}

double JustifiedRowsModel::contentYForAnchor(const QString &id, double offset) const
{
    return m_layout.contentYForAnchor(id, offset, m_anchorInset).value_or(qQNaN());
}

double JustifiedRowsModel::centeredContentY(const QString &id, double contentY, double viewHeight,
                                            double topInset) const
{
    return m_layout.centeredContentY(id, contentY, viewHeight, topInset).value_or(qQNaN());
}
