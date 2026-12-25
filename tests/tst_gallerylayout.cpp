#include <QtTest>

#include "core/galleryLayout.h"

#include <cmath>

using namespace panbooru::core;

namespace
{

QList<GalleryPost> randomPosts(int count, unsigned seed, int firstId = 0)
{
    QList<GalleryPost> posts;
    unsigned state = seed;
    const auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return double(state) / 4294967296.0;
    };
    for (int i = 0; i < count; ++i)
        posts.push_back({QStringLiteral("p%1").arg(firstId + i), 200 + std::floor(next() * 3800),
                      200 + std::floor(next() * 3800)});
    return posts;
}

bool sameRow(const GalleryRow &a, const GalleryRow &b)
{
    if (a.y != b.y || a.height != b.height || a.firstIndex != b.firstIndex ||
        a.count != b.count)
        return false;
    return true;
}

bool sameRows(const QList<GalleryRow> &a, const QList<GalleryRow> &b)
{
    if (a.size() != b.size())
        return false;
    for (int i = 0; i < a.size(); ++i) {
        if (!sameRow(a[i], b[i]))
            return false;
    }
    return true;
}

GalleryLayout layoutOf(const QList<GalleryPost> &posts, double width, double target)
{
    GalleryLayout layout;
    layout.setContainerWidth(width);
    layout.setTargetHeight(target);
    layout.setPosts(posts);
    return layout;
}

} // namespace

class TstGalleryLayout : public QObject
{
    Q_OBJECT

private slots:
    void rowsFollowJustifyRowsWithGaps()
    {
        const QList<GalleryPost> posts = randomPosts(120, 7);
        const GalleryLayout layout = layoutOf(posts, 900, 140);

        QList<JustifiedItem> items;
        for (const GalleryPost &p : posts)
            items.push_back({p.id, p.width, p.height});
        const QList<JustifiedRow> expected = justifyRows(items, 900, 140);

        QCOMPARE(layout.rowCount(), expected.size());
        double y = 0;
        int index = 0;
        for (int r = 0; r < expected.size(); ++r) {
            const GalleryRow &row = layout.rows()[r];
            QCOMPARE(row.y, y);
            QCOMPARE(row.firstIndex, index);
            const QList<GalleryTile> tiles = layout.tiles(r);
            QCOMPARE(row.count, expected[r].size());
            QCOMPARE(tiles.size(), expected[r].size());
            double x = 0;
            for (int t = 0; t < tiles.size(); ++t) {
                QCOMPARE(tiles[t].id, expected[r][t].id);
                QCOMPARE(tiles[t].width, expected[r][t].width);
                QCOMPARE(tiles[t].height, expected[r][t].height);
                QCOMPARE(tiles[t].x, x);
                QCOMPARE(tiles[t].index, index);
                x += expected[r][t].width + thumbnailGap;
                ++index;
            }
            QCOMPARE(row.height, expected[r].first().height);
            y += row.height + thumbnailGap;
        }
        QCOMPARE(layout.totalHeight(), layout.rows().last().y + layout.rows().last().height);
    }

    void emptyLayout()
    {
        GalleryLayout layout;
        QCOMPARE(layout.rowCount(), 0);
        QCOMPARE(layout.totalHeight(), 0.0);
        QCOMPARE(layout.rowAt(10), -1);
        QCOMPARE(layout.indexAt(1, 1), -1);
        QVERIFY(!layout.anchorFor(0).valid());
        QVERIFY(!layout.contentYForAnchor("x", 0).has_value());
    }

    void appendMatchesFullLayoutAndKeepsEarlierRows()
    {
        const QList<GalleryPost> all = randomPosts(300, 11);
        for (const int batch : {1, 7, 40, 100}) {
            GalleryLayout layout;
            layout.setContainerWidth(1000);
            layout.setTargetHeight(160);
            for (int at = 0; at < all.size(); at += batch) {
                const QList<GalleryRow> before = layout.rows();
                const int changed = layout.append(all.mid(at, batch));
                // Rows before the reported index are bit-identical.
                QVERIFY(changed <= before.size());
                for (int r = 0; r < changed; ++r)
                    QVERIFY(sameRow(before[r], layout.rows()[r]));
            }
            QVERIFY(sameRows(layout.rows(), layoutOf(all, 1000, 160).rows()));
        }
    }

    void widthAndHeightChangesRelayout()
    {
        const QList<GalleryPost> posts = randomPosts(80, 3);
        GalleryLayout layout = layoutOf(posts, 800, 150);
        QVERIFY(!layout.setContainerWidth(800));
        QVERIFY(layout.setContainerWidth(1200));
        QVERIFY(sameRows(layout.rows(), layoutOf(posts, 1200, 150).rows()));
        QVERIFY(layout.setTargetHeight(90));
        QVERIFY(sameRows(layout.rows(), layoutOf(posts, 1200, 90).rows()));
    }

    // G84: rows filled around an anchor hold every post once, in order, also with a very wide post
    // (a panorama) among the first ones.
    void refillWithAVeryWidePostKeepsRowsInOrder()
    {
        QList<GalleryPost> posts;
        for (const int width : {100, 75, 75, 75, 75, 71, 71, 178, 800, 133, 70, 80, 150, 133, 70})
            posts.push_back({QStringLiteral("p%1").arg(posts.size()), double(width), 100});
        while (posts.size() < 40)
            posts.push_back({QStringLiteral("p%1").arg(posts.size()), 75, 100});
        // A phone's width, scrolled to the row that p15 begins, then larger thumbnails.
        GalleryLayout layout = layoutOf(posts, 359, 190);
        QCOMPARE(layout.rows()[layout.rowForIndex(15)].firstIndex, 15);
        layout.setTargetHeight(250, 15);
        QStringList rows;
        int next = 0;
        bool ordered = true;
        for (const GalleryRow &row : layout.rows()) {
            rows << QStringLiteral("%1+%2").arg(row.firstIndex).arg(row.count);
            ordered = ordered && row.count > 0 && row.firstIndex == next;
            next = row.firstIndex + row.count;
        }
        QVERIFY2(ordered && next == posts.size() && std::isfinite(layout.totalHeight()),
                 qPrintable(QStringLiteral("rows %1, height %2").arg(rows.join(u' ')).arg(layout.totalHeight())));
    }

    // Resizing the width: the same posts in each row, in their own shapes, filling the width.
    void widthKeepsTheRows()
    {
        const QList<GalleryPost> posts = randomPosts(400, 21);
        GalleryLayout layout = layoutOf(posts, 1200, 150);
        const QList<GalleryRow> before = layout.rows();
        const auto check = [&](double width) {
            QCOMPARE(layout.rowCount(), before.size());
            for (int r = 0; r < before.size(); ++r) {
                QCOMPARE(layout.rows()[r].firstIndex, before[r].firstIndex);
                const QList<GalleryTile> tiles = layout.tiles(r);
                for (const GalleryTile &t : tiles) {
                    const GalleryPost &p = posts[t.index];
                    QVERIFY(qAbs(t.width / t.height - p.width / p.height) < 1e-9);
                }
                const double right = tiles.last().x + tiles.last().width;
                if (r < before.size() - 1)
                    QVERIFY(qAbs(right - width) < 1e-6);
                else
                    QVERIFY(right <= width + 1e-6);
            }
        };
        for (const double width : {1199.0, 1100.0, 1021.0, 1300.0, 1379.0}) {
            QVERIFY(layout.setContainerWidth(width, 200));
            check(width);
        }
        // Pages that load meanwhile get rows like the others'.
        GalleryLayout paged = layoutOf(posts.mid(0, 250), 1200, 150);
        paged.setContainerWidth(1050);
        paged.append(posts.mid(250));
        layout.setContainerWidth(1050);
        QVERIFY(sameRows(paged.rows(), layout.rows()));
        // Back again: exactly as it was.
        layout.setContainerWidth(1200);
        QVERIFY(sameRows(layout.rows(), before));
        // Too far off: filled anew.
        layout.setContainerWidth(1019);
        QVERIFY(sameRows(layout.rows(), layoutOf(posts, 1019, 150).rows()));
    }

    // Rows filled anew start at the post in view, so few posts near it change rows per step.
    void refillsFromTheAnchor()
    {
        const QList<GalleryPost> posts = randomPosts(3000, 33);
        GalleryLayout layout = layoutOf(posts, 1200, 150);
        const int anchor = layout.rows()[layout.rowForIndex(2000)].firstIndex;
        int moved = 0;
        const auto rowsBelow = [&] {
            QHash<int, int> out;
            const int first = layout.rowForIndex(anchor);
            for (int r = first; r < first + 6; ++r)
                for (const GalleryTile &t : layout.tiles(r))
                    out.insert(t.index, r - first);
            return out;
        };
        QHash<int, int> last = rowsBelow();
        for (double height = 150.5; height <= 230; height += 0.5) {
            layout.setTargetHeight(height, anchor);
            QCOMPARE(layout.rows()[layout.rowForIndex(anchor)].firstIndex, anchor);
            // Every post once, in order, and no row out of size, also at the top of the list. (A
            // very wide post makes a low row wherever the rows start.)
            const GalleryLayout plain = layoutOf(posts, 1200, height);
            double lowest = height;
            for (const GalleryRow &row : plain.rows())
                lowest = std::min(lowest, row.height);
            int next = 0;
            for (int r = 0; r < layout.rowCount(); ++r) {
                const GalleryRow &row = layout.rows()[r];
                QCOMPARE(row.firstIndex, next);
                QVERIFY(row.count > 0);
                next += row.count;
                QVERIFY2(row.height > lowest * 0.75 && row.height < height * 1.6,
                         qPrintable(QString("row %1: %2 of %3").arg(r).arg(row.height).arg(height)));
            }
            QCOMPARE(next, 3000);
            const QHash<int, int> now = rowsBelow();
            for (auto it = now.cbegin(); it != now.cend(); ++it)
                moved += last.contains(it.key()) && last.value(it.key()) != it.value();
            last = now;
        }
        // 160 steps of about 40 posts; filled from the first post it is several hundred.
        QVERIFY2(moved < 120, qPrintable(QString::number(moved)));
        // In the first rows of the list nothing changes: they start at the first post.
        layout.setTargetHeight(150, 3);
        QVERIFY(sameRows(layout.rows(), layoutOf(posts, 1200, 150).rows()));
    }

    void clampsNarrowContainers()
    {
        GalleryLayout layout;
        layout.setContainerWidth(100);
        QCOMPARE(layout.containerWidth(), GalleryLayout::minContainerWidth);
    }

    void rowAndIndexLookups()
    {
        const GalleryLayout layout = layoutOf(randomPosts(60, 5), 700, 120);
        for (int i = 0; i < 60; ++i) {
            const int row = layout.rowForIndex(i);
            QVERIFY(row >= 0);
            const GalleryRow &r = layout.rows()[row];
            QVERIFY(i >= r.firstIndex && i < r.firstIndex + r.count);
            const GalleryTile tile = layout.tileAt(i);
            QCOMPARE(tile.index, i);
            QCOMPARE(layout.indexAt(tile.x + tile.width / 2, r.y + r.height / 2), i);
            QCOMPARE(layout.indexAt(tile.x, r.y), i);
        }
        QCOMPARE(layout.rowForIndex(-1), -1);
        QCOMPARE(layout.rowForIndex(60), -1);
        QCOMPARE(layout.indexOfId("p17"), 17);
        QCOMPARE(layout.indexOfId("missing"), -1);

        const GalleryRow &first = layout.rows()[0];
        // The gap below a row and the area right of the last row's tiles are misses.
        QCOMPARE(layout.indexAt(10, first.y + first.height + thumbnailGap / 2), -1);
        const GalleryRow &last = layout.rows().last();
        const GalleryTile lastTile = layout.tileAt(59);
        if (lastTile.x + lastTile.width + 5 < 700)
            QCOMPARE(layout.indexAt(lastTile.x + lastTile.width + 5, last.y + 1), -1);
        // Past the end clamps into the last row but the vertical extent misses.
        QCOMPARE(layout.indexAt(10, layout.totalHeight() + 50), -1);
        QCOMPARE(layout.rowAt(-100), 0);
    }

    void anchorMatchesWebClientCapture()
    {
        const GalleryLayout layout = layoutOf(randomPosts(200, 9), 900, 150);
        const double inset = 8;
        for (const double y : {0.0, 1.0, 140.0, 777.7, 2500.0}) {
            const GalleryAnchor anchor = layout.anchorFor(y);
            QVERIFY(anchor.valid());
            const int row = layout.rowForIndex(layout.indexOfId(anchor.id));
            const GalleryRow &r = layout.rows()[row];
            // First tile whose bottom is below the line; offset is its top relative to the line.
            QVERIFY(r.y + r.height > y + inset);
            if (row > 0)
                QVERIFY(layout.rows()[row - 1].y + layout.rows()[row - 1].height <= y + inset);
            QCOMPARE(anchor.id, layout.tiles(row).first().id);
            QCOMPARE(anchor.offset, r.y - (y + inset));
            QCOMPARE(*layout.contentYForAnchor(anchor.id, anchor.offset), y);
        }
        QVERIFY(!layout.anchorFor(layout.totalHeight() + 100).valid());
        QVERIFY(!layout.contentYForAnchor("nope", 0).has_value());
    }

    void anchorSurvivesWidthAndSizeChanges()
    {
        const QList<GalleryPost> posts = randomPosts(400, 21);
        GalleryLayout layout = layoutOf(posts, 1000, 180);
        const double scrollY = 3200;
        const GalleryAnchor anchor = layout.anchorFor(scrollY);
        QVERIFY(anchor.valid());

        // Sidebar resize: same anchor tile ends up at the same offset below the line.
        layout.setContainerWidth(760);
        const double afterResize = *layout.contentYForAnchor(anchor.id, anchor.offset);
        const GalleryAnchor again = layout.anchorFor(afterResize);
        const double top = *layout.yForId(anchor.id);
        QCOMPARE(top - (afterResize + GalleryLayout::defaultAnchorInset), anchor.offset);
        QVERIFY(again.valid());

        // Thumbnail size change.
        layout.setTargetHeight(110);
        const double afterSize = *layout.contentYForAnchor(anchor.id, anchor.offset);
        QCOMPARE(*layout.yForId(anchor.id) - (afterSize + GalleryLayout::defaultAnchorInset),
                 anchor.offset);

        // Appending later pages never moves earlier tiles, so the anchor stays put.
        const double beforeAppend = *layout.yForId(anchor.id);
        layout.append(randomPosts(50, 99, 400));
        QCOMPARE(*layout.yForId(anchor.id), beforeAppend);
    }

    void centersRowOfPost()
    {
        const GalleryLayout layout = layoutOf(randomPosts(200, 4), 900, 150);
        const double viewHeight = 700;
        const double topInset = 60;
        const QString id = QStringLiteral("p120");
        const double y = *layout.centeredContentY(id, 0, viewHeight, topInset);
        const GalleryRow &row = layout.rows()[layout.rowForIndex(layout.indexOfId(id))];
        const double rowCenter = row.y + row.height / 2;
        QVERIFY(std::abs(rowCenter - ((y + topInset) + (y + viewHeight)) / 2) < 1e-9);
        // Already centered (within half a pixel): no movement.
        QCOMPARE(*layout.centeredContentY(id, y, viewHeight, topInset), y);
        QVERIFY(!layout.centeredContentY("missing", 0, viewHeight, topInset).has_value());
    }

    void duplicateIdsResolveToFirst()
    {
        QList<GalleryPost> posts = randomPosts(10, 1);
        posts.append(posts[2]);
        const GalleryLayout layout = layoutOf(posts, 500, 100);
        QCOMPARE(layout.indexOfId("p2"), 2);
    }
};

QTEST_APPLESS_MAIN(TstGalleryLayout)
#include "tst_gallerylayout.moc"
