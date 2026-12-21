#pragma once

#include "core/justify.h"

#include <QHash>
#include <QList>
#include <QString>

#include <optional>

namespace panbooru::core
{

/// Row layout and item-based scroll anchoring for the gallery, on top of `justifyRows`.
///
/// Rows are laid out top to bottom with `thumbnailGap` between rows and between tiles (the web
/// client's CSS grid/flex gap). Appending posts at an unchanged width re-justifies only from the
/// last row (the only row that can change), so earlier rows keep their exact geometry.
///
/// A new width keeps the posts of each row and only scales the rows, so nothing jumps to another
/// row while the grid is resized. Rows are filled anew when that would make them more than
/// `keepRowsWithin` larger or smaller, and for a new target height: outwards from the post in view
/// (`anchor`), because filled from the first post on, every change of a row above adds up until
/// the rows in view are entirely different ones at each step.
///
/// A resize lays out every post on each frame, so a row only knows which posts it has; `tiles`
/// works out where they are for the rows that are drawn.

struct GalleryPost {
    QString id;
    double width = 0;
    double height = 0;
};

struct GalleryTile {
    int index = 0; // index into the post list
    QString id;
    double x = 0; // within the row
    double width = 0;
    double height = 0;
};

struct GalleryRow {
    double y = 0;
    double height = 0;
    int firstIndex = 0; // index of the first tile's post
    int count = 0;      // tiles (GalleryLayout::tiles)
};

/// Scroll anchor: the first tile whose bottom is below the anchor line, and where its top sits
/// relative to that line (port of `captureAnchor` in the web client's explore page). Invalid
/// (empty id) when the layout is empty or scrolled past the last row.
struct GalleryAnchor {
    QString id;
    double offset = 0;
    bool valid() const { return !id.isEmpty(); }
};

class GalleryLayout
{
public:
    /// The web client never lays out narrower than this (`Math.max(galleryWidth, 320)`).
    static constexpr double minContainerWidth = 320;
    /// The anchor line sits this far below the visible top (`anchorInset` in the web client).
    static constexpr double defaultAnchorInset = 8;

    /// How far a width may be from the one the rows were filled for before they are filled anew.
    static constexpr double keepRowsWithin = 0.15;

    double containerWidth() const { return m_containerWidth; }
    double targetHeight() const { return m_targetHeight; }
    /// Return true when the layout changed (all rows are recomputed). When rows are filled anew,
    /// post `anchor` starts one, unless it is within the first rows of the list.
    bool setContainerWidth(double width, int anchor = 0);
    bool setTargetHeight(double height, int anchor = 0);

    const QList<GalleryPost> &posts() const { return m_posts; }
    const QList<GalleryRow> &rows() const { return m_rows; }
    /// The tiles of row `row`; those of rows just filled from the first post on are exactly the ones
    /// `justifyRows` makes.
    QList<GalleryTile> tiles(int row) const;
    /// The tile of post `index`; an `index` of -1 in it when there is none.
    GalleryTile tileAt(int index) const;
    qsizetype rowCount() const { return m_rows.size(); }
    /// Content height: last row bottom, 0 when empty.
    double totalHeight() const;

    /// Replaces all posts and recomputes every row.
    void setPosts(const QList<GalleryPost> &posts);
    /// Appends posts. Returns the index of the first row that changed (rows before it are
    /// untouched); equals `rowCount()` before the call when only new rows were added.
    int append(const QList<GalleryPost> &posts);
    void clear();

    /// Row holding post `index`, or -1.
    int rowForIndex(int index) const;
    /// Index of the row whose vertical extent contains `y` (the gap below a row belongs to
    /// that row); clamps to the first/last row; -1 when empty.
    int rowAt(double y) const;
    /// Post index under (x, y) or -1 (gaps and areas right of a short last row miss).
    int indexAt(double x, double y) const;
    /// Index of the post with `id`, or -1.
    int indexOfId(const QString &id) const;
    /// Top of the tile row holding `id` in content coordinates, or nullopt when unknown.
    std::optional<double> yForId(const QString &id) const;

    GalleryAnchor anchorFor(double contentY, double inset = defaultAnchorInset) const;
    /// Content Y that puts the anchor's tile back at the same offset below the anchor line;
    /// nullopt when the id is not in the layout.
    std::optional<double> contentYForAnchor(const QString &id, double offset,
                                            double inset = defaultAnchorInset) const;
    /// Content Y that centers the row holding `id` in the area below `topInset`; returns
    /// `currentY` when already centered (within 0.5px) and nullopt when the id is unknown.
    std::optional<double> centeredContentY(const QString &id, double currentY, double viewHeight,
                                           double topInset) const;

private:
    void refill(int anchor);
    void fillFrom(int firstIndex);
    void placeFrom(int firstRow);
    bool fills(double ratio, int count) const;
    void rebuildIndex();

    static double ratioOf(const GalleryPost &post);

    QList<GalleryPost> m_posts;
    QList<double> m_ratios; // width / height per post
    QList<GalleryRow> m_rows;
    QHash<QString, int> m_indexById;
    double m_containerWidth = minContainerWidth;
    double m_filledWidth = minContainerWidth; // the container width the rows were filled for
    double m_targetHeight = 190;
};

} // namespace panbooru::core
