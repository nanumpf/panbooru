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
};

QTEST_GUILESS_MAIN(TstJustifiedRowsModel)
#include "tst_justifiedrowsmodel.moc"
