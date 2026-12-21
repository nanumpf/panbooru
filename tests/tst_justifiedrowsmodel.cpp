#include "justifiedrowsmodel.h"

#include <QSignalSpy>
#include <QtTest>

namespace
{
QVariantList posts(int count, int width = 400, int height = 300)
{
    QVariantList out;
    for (int i = 0; i < count; ++i) {
        QVariantList tags;
        for (int t = 0; t < 10; ++t)
            tags.append(QStringLiteral("tag%1").arg(t));
        out.append(QVariantMap{{"id", QStringLiteral("p%1").arg(i)},
                               {"remoteId", QString::number(1000 + i)},
                               {"width", width},
                               {"height", height},
                               {"mediaRef", QStringLiteral("r:%1").arg(i)},
                               {"tags", tags},
                               {"fileUrl", QStringLiteral("https://img.example/%1.png").arg(i)}});
    }
    return out;
}

QVariantList tilesOf(const JustifiedRowsModel &m, int row)
{
    return m.data(m.index(row), JustifiedRowsModel::TilesRole).toList();
}
} // namespace

class TstJustifiedRowsModel : public QObject
{
    Q_OBJECT
private slots:
    void tilesCarryAThinPost()
    {
        JustifiedRowsModel m;
        m.setGeometry(1200, 190);
        m.setPosts(posts(12));
        QVERIFY(m.rowCount() > 0);
        const QVariantMap tile = tilesOf(m, 0).first().toMap();
        const QVariantMap post = tile.value("post").toMap();
        QCOMPARE(post.value("id").toString(), QString("p0"));
        QCOMPARE(post.value("remoteId").toString(), QString("1000"));
        QCOMPARE(post.value("mediaRef").toString(), QString("r:0"));
        QCOMPARE(post.value("label").toString(), QString("tag0 tag1 tag2 tag3 tag4 tag5 tag6 tag7"));
        QVERIFY(!post.contains("tags"));    // the full post stays behind postAt
        QVERIFY(!post.contains("fileUrl"));
        QVERIFY(!post.contains("kind"));    // only keys the post has
        QCOMPARE(m.postAt(0).value("fileUrl").toString(), QString("https://img.example/0.png"));
    }

    void appendedPostsGetThinPostsToo()
    {
        JustifiedRowsModel m;
        m.setGeometry(1200, 190);
        m.setPosts(posts(3));
        m.appendPosts(posts(9));
        const int last = m.rowCount() - 1;
        const QVariantMap tile = tilesOf(m, last).last().toMap();
        QCOMPARE(tile.value("post").toMap().value("id").toString(),
                 m.postAt(tile.value("index").toInt()).value("id").toString());
    }

    void tilePoolOnlyGrows()
    {
        JustifiedRowsModel m;
        QSignalSpy spy(&m, &JustifiedRowsModel::maxTilesPerRowChanged);
        m.setGeometry(1200, 190);
        m.setPosts(posts(30, 300, 600)); // tall posts: many per row
        const int wide = m.maxTilesPerRow();
        QVERIFY(wide > 1);
        int most = 0;
        for (int r = 0; r < m.rowCount(); ++r)
            most = std::max(most, int(tilesOf(m, r).size()));
        QCOMPARE(wide, most);
        const int signals_ = int(spy.count());
        // Fewer tiles per row afterwards: the pool keeps its size and says nothing.
        m.setPosts(posts(30, 900, 300));
        QCOMPARE(m.maxTilesPerRow(), wide);
        QCOMPARE(int(spy.count()), signals_);
        // The same list again: no change either.
        m.setPosts(posts(30, 300, 600));
        QCOMPARE(int(spy.count()), signals_);
    }

    // Dragging the sidebar edge or the size slider lays out the same posts many times a second:
    // the rows that stay change in place (the view keeps their delegates), and rows come or go
    // only at the end. A reset would rebuild every row and tile on each step.
    void geometryChangesRowsInPlace()
    {
        JustifiedRowsModel m;
        m.setGeometry(1200, 190);
        m.setPosts(posts(60));
        const int before = m.rowCount();
        QSignalSpy reset(&m, &QAbstractItemModel::modelReset);
        QSignalSpy removed(&m, &QAbstractItemModel::rowsRemoved);
        QSignalSpy inserted(&m, &QAbstractItemModel::rowsInserted);
        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        QSignalSpy count(&m, &JustifiedRowsModel::countChanged);

        m.setGeometry(1200, 260); // taller rows: fewer tiles each, more rows
        const int taller = m.rowCount();
        QVERIFY(taller > before);
        QCOMPARE(reset.count(), 0);
        QCOMPARE(removed.count(), 0);
        QCOMPARE(inserted.count(), 1);
        QCOMPARE(inserted.first().at(1).toInt(), before);
        QCOMPARE(inserted.first().at(2).toInt(), taller - 1);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().at(0).toModelIndex().row(), 0);
        QCOMPARE(changed.first().at(1).toModelIndex().row(), before - 1);
        QCOMPARE(count.count(), 1);

        m.setContainerWidth(1800); // wider: fewer rows
        const int wider = m.rowCount();
        QVERIFY(wider < taller);
        QCOMPARE(reset.count(), 0);
        QCOMPARE(removed.count(), 1);
        QCOMPARE(removed.first().at(1).toInt(), wider);
        QCOMPARE(removed.first().at(2).toInt(), taller - 1);
        QCOMPARE(changed.count(), 2);
        QCOMPARE(changed.last().at(1).toModelIndex().row(), wider - 1);

        // Every post is still shown once, in order.
        int next = 0;
        for (int r = 0; r < m.rowCount(); ++r)
            for (const QVariant &tile : tilesOf(m, r))
                QCOMPARE(tile.toMap().value("index").toInt(), next++);
        QCOMPARE(next, 60);

        // Nothing changes: nothing is said.
        m.setTargetHeight(260);
        m.setContainerWidth(1800);
        QCOMPARE(changed.count(), 2);
    }

    // The thumbnail cache is keyed by decode size: a post keeps its size while its tile is
    // resized a little or moves to another row, so a resize draws from the cache instead of
    // loading (and blanking) every tile again. It grows past it, or shrinks well below it.
    void decodeSizeStaysWhileTheTileIsResized()
    {
        const auto decodeOf = [](const JustifiedRowsModel &m, int post) {
            for (const QVariant &t : tilesOf(m, m.rowForIndex(post)))
                if (t.toMap().value("index").toInt() == post)
                    return QSizeF(t.toMap().value("post").toMap().value("decodeWidth").toDouble(),
                                  t.toMap().value("post").toMap().value("decodeHeight").toDouble());
            return QSizeF();
        };
        const auto tileOf = [](const JustifiedRowsModel &m, int post) {
            for (const QVariant &t : tilesOf(m, m.rowForIndex(post)))
                if (t.toMap().value("index").toInt() == post)
                    return QSizeF(t.toMap().value("width").toDouble(),
                                  t.toMap().value("height").toDouble());
            return QSizeF();
        };
        JustifiedRowsModel m;
        m.setGeometry(1200, 190);
        m.setPosts(posts(60));
        const QSizeF first = decodeOf(m, 20);
        const QSizeF tile = tileOf(m, 20);
        QVERIFY(first.width() >= tile.width() && first.height() >= tile.height());
        const int row = m.rowForIndex(20);
        for (int width = 1190; width >= 990; width -= 3) {
            m.setContainerWidth(width);
            QCOMPARE(decodeOf(m, 20), first);
        }
        QVERIFY(m.rowForIndex(20) != row); // it moved, and kept its size
        m.setTargetHeight(300); // much bigger: a bigger decode
        const QSizeF bigger = decodeOf(m, 20);
        QVERIFY(bigger.height() >= tileOf(m, 20).height());
        QVERIFY(bigger.height() > first.height());
        m.setTargetHeight(100); // much smaller: a smaller one
        QVERIFY(decodeOf(m, 20).height() < bigger.height());
        QVERIFY(decodeOf(m, 20).height() >= tileOf(m, 20).height());
    }

    // A Multi-Booru tile that gained a copy: only its row says that it changed.
    void updatesPostsInPlace()
    {
        JustifiedRowsModel m;
        m.setGeometry(1200, 190);
        m.setPosts(posts(30));
        const int row = m.rowForIndex(12);
        QVERIFY(row > 0);
        const QVariantList before = tilesOf(m, row);
        const double height = m.totalHeight();
        QSignalSpy reset(&m, &QAbstractItemModel::modelReset);
        QSignalSpy inserted(&m, &QAbstractItemModel::rowsInserted);
        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);

        QVariantMap post = m.postAt(12);
        post.insert("actId", "safebooru.org:7");
        post.insert("mediaRef", "r:better");
        post.insert("tags", QStringList{"better"});
        QVariantMap same = m.postAt(20); // nothing a tile draws or looks up differs
        same.insert("score", 5);
        m.updatePosts({post, same, QVariantMap{{"id", "unknown"}}});

        QCOMPARE(m.postAt(12), post);
        QCOMPARE(m.postAt(20), same);
        QCOMPARE(m.postCount(), 30);
        QCOMPARE(m.indexOfId("p12"), 12);
        QCOMPARE(m.totalHeight(), height);
        QCOMPARE(reset.count(), 0);
        QCOMPARE(inserted.count(), 0);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().at(0).toModelIndex().row(), row);
        QCOMPARE(changed.first().at(1).toModelIndex().row(), row);
        const QVariantList after = tilesOf(m, row);
        QCOMPARE(after.size(), before.size());
        for (int i = 0; i < after.size(); ++i) {
            const QVariantMap tile = after[i].toMap();
            for (const char *key : {"index", "id", "x", "width", "height"})
                QCOMPARE(tile.value(key), before[i].toMap().value(key));
            if (tile.value("index").toInt() != 12)
                continue;
            const QVariantMap thin = tile.value("post").toMap();
            QCOMPARE(thin.value("actId").toString(), QString("safebooru.org:7"));
            QCOMPARE(thin.value("label").toString(), QString("better"));
            // The same file: the thumbnail on screen stays.
            QCOMPARE(thin.value("mediaRef").toString(), QString("r:12"));
        }
        // A width change lays out the same posts again.
        m.setGeometry(900, 190);
        QCOMPARE(m.postAt(12), post);
    }

    // A copy found later on another booru reaches the tile, which shows the booru's icon.
    void thinPostCarriesTheCopies()
    {
        JustifiedRowsModel m;
        m.setGeometry(1200, 190);
        m.setPosts(posts(1));
        const auto thin = [&] { return tilesOf(m, 0).first().toMap().value("post").toMap(); };
        QVERIFY(!thin().contains("copies"));
        QVariantMap post = m.postAt(0);
        const QVariantList copies{QVariantMap{{"id", "0"}, {"booru", "gelbooru"}},
                                  QVariantMap{{"id", "tbib.org:3"}, {"booru", "tbib.org"}}};
        post.insert("copies", copies);
        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        m.updatePosts({post});
        QCOMPARE(changed.count(), 1);
        QCOMPARE(thin().value("copies").toList(), copies);
    }

    // The thumbnail on screen failed: the tile asks for the newest copy's.
    void failedThumbnailTakesTheNewCopys()
    {
        JustifiedRowsModel m;
        m.setGeometry(1200, 190);
        m.setPosts(posts(30));
        const int row = m.rowForIndex(12);
        const auto thin = [&] {
            for (const QVariant &tile : tilesOf(m, row))
                if (tile.toMap().value("index").toInt() == 12)
                    return tile.toMap().value("post").toMap();
            return QVariantMap();
        };
        QVERIFY(!thin().contains("betterThumb"));
        QVariantMap post = m.postAt(12);
        post.insert("actId", "safebooru.org:7");
        post.insert("mediaRef", "r:better");
        post.insert("previewRef", "r:betterPreview");
        m.updatePosts({post});
        QCOMPARE(thin().value("mediaRef").toString(), QString("r:12"));
        QVERIFY(!thin().contains("previewRef"));
        QVERIFY(thin().value("betterThumb").toBool());

        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        m.useBetterThumb("p12");
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().at(0).toModelIndex().row(), row);
        QCOMPARE(thin().value("mediaRef").toString(), QString("r:better"));
        QCOMPARE(thin().value("previewRef").toString(), QString("r:betterPreview"));
        QVERIFY(!thin().contains("betterThumb"));
        // Nothing newer, or no such post: nothing to say.
        m.useBetterThumb("p12");
        m.useBetterThumb("p11");
        m.useBetterThumb("unknown");
        QCOMPARE(changed.count(), 1);
    }
};

QTEST_GUILESS_MAIN(TstJustifiedRowsModel)
#include "tst_justifiedrowsmodel.moc"
