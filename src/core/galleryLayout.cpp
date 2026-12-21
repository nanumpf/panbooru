#include "core/galleryLayout.h"

#include "core/galleryscroll.h"

#include <algorithm>
#include <cmath>

namespace panbooru::core
{

bool GalleryLayout::setContainerWidth(double width)
{
    width = std::max(width, minContainerWidth);
    if (width == m_containerWidth)
        return false;
    m_containerWidth = width;
    relayoutFrom(0, 0);
    return true;
}

bool GalleryLayout::setTargetHeight(double height)
{
    if (height == m_targetHeight)
        return false;
    m_targetHeight = height;
    relayoutFrom(0, 0);
    return true;
}

double GalleryLayout::totalHeight() const
{
    return m_rows.isEmpty() ? 0 : m_rows.last().y + m_rows.last().height;
}

void GalleryLayout::rebuildIndex()
{
    m_indexById.clear();
    m_indexById.reserve(m_posts.size());
    for (int i = 0; i < m_posts.size(); ++i) {
        // First occurrence wins, like `querySelector` on the first matching tile.
        if (!m_indexById.contains(m_posts[i].id))
            m_indexById.insert(m_posts[i].id, i);
    }
}

double GalleryLayout::ratioOf(const GalleryPost &post)
{
    return post.width / std::max(post.height, 1.0);
}

void GalleryLayout::setPosts(const QList<GalleryPost> &posts)
{
    m_posts = posts;
    m_ratios.clear();
    m_ratios.reserve(posts.size());
    for (const GalleryPost &post : posts)
        m_ratios.append(ratioOf(post));
    rebuildIndex();
    relayoutFrom(0, 0);
}

void GalleryLayout::clear()
{
    m_posts.clear();
    m_ratios.clear();
    m_rows.clear();
    m_indexById.clear();
}

int GalleryLayout::append(const QList<GalleryPost> &posts)
{
    if (posts.isEmpty())
        return int(m_rows.size());
    const int firstNew = int(m_posts.size());
    m_posts.append(posts);
    for (int i = firstNew; i < m_posts.size(); ++i) {
        m_ratios.append(ratioOf(m_posts[i]));
        if (!m_indexById.contains(m_posts[i].id))
            m_indexById.insert(m_posts[i].id, i);
    }
    if (m_rows.isEmpty()) {
        relayoutFrom(0, 0);
        return 0;
    }
    // Only the last row can absorb new tiles; every earlier row is complete and unchanged.
    const int tail = int(m_rows.size()) - 1;
    relayoutFrom(m_rows[tail].firstIndex, tail);
    return tail;
}

void GalleryLayout::relayoutFrom(int firstIndex, int firstRow)
{
    // `justifyRows` without building its rows: the same sums in the same order, so the same
    // doubles (tst_gallerylayout compares them).
    m_rows.resize(firstRow);
    double y = firstRow > 0 ? m_rows.last().y + m_rows.last().height + thumbnailGap : 0;
    const double *ratios = m_ratios.constData();
    const int count = int(m_ratios.size());
    int first = firstIndex;
    double ratio = 0;
    const auto add = [&](int end, double height) {
        m_rows.append({y, height, first, end - first});
        y += height + thumbnailGap;
        first = end;
        ratio = 0;
    };
    for (int i = firstIndex; i < count; ++i) {
        ratio += ratios[i];
        const int inRow = i + 1 - first;
        const double gaps = thumbnailGap * (inRow - 1);
        if (inRow > 1 && ratio * m_targetHeight + gaps >= m_containerWidth)
            add(i + 1, (m_containerWidth - gaps) / ratio);
    }
    if (first < count)
        add(count, m_targetHeight);
}

QList<GalleryTile> GalleryLayout::tiles(int row) const
{
    QList<GalleryTile> out;
    if (row < 0 || row >= m_rows.size())
        return out;
    const GalleryRow &r = m_rows[row];
    out.reserve(r.count);
    double x = 0;
    for (int i = r.firstIndex; i < r.firstIndex + r.count; ++i) {
        const double width = m_ratios[i] * r.height;
        out.push_back({i, m_posts[i].id, x, width, r.height});
        x += width + thumbnailGap;
    }
    return out;
}

GalleryTile GalleryLayout::tileAt(int index) const
{
    const int row = rowForIndex(index);
    if (row < 0)
        return {-1, {}, 0, 0, 0};
    return tiles(row)[index - m_rows[row].firstIndex];
}

int GalleryLayout::rowForIndex(int index) const
{
    if (index < 0 || index >= m_posts.size() || m_rows.isEmpty())
        return -1;
    const auto it =
        std::upper_bound(m_rows.cbegin(), m_rows.cend(), index,
                         [](int value, const GalleryRow &row) { return value < row.firstIndex; });
    return int(it - m_rows.cbegin()) - 1;
}

int GalleryLayout::rowAt(double y) const
{
    if (m_rows.isEmpty())
        return -1;
    const auto it =
        std::upper_bound(m_rows.cbegin(), m_rows.cend(), y,
                         [](double value, const GalleryRow &row) { return value < row.y; });
    return std::max(0, int(it - m_rows.cbegin()) - 1);
}

int GalleryLayout::indexAt(double x, double y) const
{
    const int rowIndex = rowAt(y);
    if (rowIndex < 0)
        return -1;
    const GalleryRow &row = m_rows[rowIndex];
    if (y < row.y || y > row.y + row.height)
        return -1;
    for (const GalleryTile &tile : tiles(rowIndex)) {
        if (x >= tile.x && x <= tile.x + tile.width)
            return tile.index;
    }
    return -1;
}

int GalleryLayout::indexOfId(const QString &id) const
{
    return m_indexById.value(id, -1);
}

std::optional<double> GalleryLayout::yForId(const QString &id) const
{
    const int row = rowForIndex(indexOfId(id));
    if (row < 0)
        return std::nullopt;
    return m_rows[row].y;
}

GalleryAnchor GalleryLayout::anchorFor(double contentY, double inset) const
{
    if (m_rows.isEmpty())
        return {};
    const double line = contentY + inset;
    // First tile (in document order) whose bottom is below the line.
    const auto it =
        std::partition_point(m_rows.cbegin(), m_rows.cend(),
                             [line](const GalleryRow &row) { return row.y + row.height <= line; });
    if (it == m_rows.cend())
        return {};
    return {m_posts[it->firstIndex].id, it->y - line};
}

std::optional<double> GalleryLayout::contentYForAnchor(const QString &id, double offset,
                                                       double inset) const
{
    const auto top = yForId(id);
    if (!top)
        return std::nullopt;
    return *top - inset - offset;
}

std::optional<double> GalleryLayout::centeredContentY(const QString &id, double currentY,
                                                      double viewHeight, double topInset) const
{
    const int rowIndex = rowForIndex(indexOfId(id));
    if (rowIndex < 0)
        return std::nullopt;
    const GalleryRow &row = m_rows[rowIndex];
    const double delta =
        galleryScrollDelta(row.y, row.y + row.height, currentY + topInset, currentY + viewHeight);
    return currentY + delta;
}

} // namespace panbooru::core
