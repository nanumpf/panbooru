#include "core/galleryLayout.h"

#include "core/galleryscroll.h"

#include <algorithm>
#include <cmath>

namespace panbooru::core
{

bool GalleryLayout::setContainerWidth(double width, int anchor)
{
    width = std::max(width, minContainerWidth);
    if (width == m_containerWidth)
        return false;
    m_containerWidth = width;
    if (std::abs(width / m_filledWidth - 1) > keepRowsWithin)
        refill(anchor);
    else
        placeFrom(0);
    return true;
}

bool GalleryLayout::setTargetHeight(double height, int anchor)
{
    if (height == m_targetHeight)
        return false;
    m_targetHeight = height;
    refill(anchor);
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
    refill(0);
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
        refill(0);
        return 0;
    }
    // Only the last row can absorb new tiles; every earlier row is complete and unchanged.
    const int tail = int(m_rows.size()) - 1;
    const int first = m_rows[tail].firstIndex;
    m_rows.resize(tail);
    fillFrom(first);
    placeFrom(tail);
    return tail;
}

bool GalleryLayout::fills(double ratio, int count) const
{
    return count > 1 && ratio * m_targetHeight + thumbnailGap * (count - 1) >= m_filledWidth;
}

void GalleryLayout::refill(int anchor)
{
    // Rows at the top that share what is left there.
    constexpr int topRows = 4;
    m_filledWidth = m_containerWidth;
    m_rows.clear();
    // Upwards from the anchor. Too close to the top to need it: from the first post, as ever.
    QList<int> starts;
    int end = std::min(anchor, int(m_ratios.size()));
    double ratio = 0;
    for (int i = end - 1; i >= 0; --i) {
        ratio += m_ratios[i];
        if (!fills(ratio, end - i))
            continue;
        starts.append(i);
        end = i;
        ratio = 0;
    }
    if (starts.size() < topRows) {
        fillFrom(0);
        placeFrom(0);
        return;
    }
    std::reverse(starts.begin(), starts.end());
    if (end > 0) {
        // Posts left over that do not fill a row: the top rows take them in, evenly.
        const int stop = starts.size() > topRows ? starts[topRows] : anchor;
        double total = 0;
        for (int i = 0; i < stop; ++i)
            total += m_ratios[i];
        starts[0] = 0;
        double sum = 0;
        int row = 1;
        for (int i = 0; i < stop && row < topRows; ++i) {
            if (i > starts[row - 1] && sum + m_ratios[i] / 2 >= total * row / topRows)
                starts[row++] = i;
            sum += m_ratios[i];
        }
        // A very wide post can be worth several rows: they are fewer then.
        starts.remove(row, topRows - row);
    }
    for (qsizetype r = 0; r < starts.size(); ++r) {
        const int next = r + 1 < starts.size() ? starts[r + 1] : anchor;
        m_rows.append({0, 0, starts[r], next - starts[r]});
    }
    fillFrom(anchor);
    placeFrom(0);
}

void GalleryLayout::fillFrom(int firstIndex)
{
    // `justifyRows` without building its rows: the same sums in the same order, so the same
    // doubles (tst_gallerylayout compares them).
    const double *ratios = m_ratios.constData();
    const int count = int(m_ratios.size());
    int first = firstIndex;
    double ratio = 0;
    for (int i = firstIndex; i < count; ++i) {
        ratio += ratios[i];
        if (!fills(ratio, i + 1 - first))
            continue;
        m_rows.append({0, 0, first, i + 1 - first});
        first = i + 1;
        ratio = 0;
    }
    if (first < count)
        m_rows.append({0, 0, first, count - first});
}

void GalleryLayout::placeFrom(int firstRow)
{
    const double *ratios = m_ratios.constData();
    double y = firstRow > 0 ? m_rows[firstRow - 1].y + m_rows[firstRow - 1].height + thumbnailGap : 0;
    for (qsizetype r = firstRow; r < m_rows.size(); ++r) {
        GalleryRow &row = m_rows[r];
        double ratio = 0;
        for (int i = row.firstIndex; i < row.firstIndex + row.count; ++i)
            ratio += ratios[i];
        row.y = y;
        row.height = (m_containerWidth - thumbnailGap * (row.count - 1)) / ratio;
        // A last row that is not full stays short, at the size of the others.
        if (r == m_rows.size() - 1 && !fills(ratio, row.count)) {
            const double height = m_targetHeight * (m_containerWidth / m_filledWidth);
            row.height = m_containerWidth == m_filledWidth ? height : std::min(height, row.height);
        }
        y += row.height + thumbnailGap;
    }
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
