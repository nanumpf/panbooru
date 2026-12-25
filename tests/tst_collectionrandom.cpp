#include <QtTest>

#include "backend/library/search.h"
#include "backendtestutil.h"

#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

// The Random order of Favorites and albums: another seed is another order, the same seed the same
// one, also page by page and after a restart. It departs from the TypeScript original, whose seed
// only rotated about 16 groups of UUIDs (docs/features/slideshow.md).

using namespace panbooru::backend;
using library::SearchSpec;

namespace
{
constexpr int kPosts = 300;

/// kPosts favorites with fixed UUIDs, all of them also in the album "al".
void fill(QSqlDatabase &db)
{
    const auto exec = [&](const QString &sql, const QVariantList &values) {
        QSqlQuery q(db);
        q.prepare(sql);
        for (const QVariant &v : values)
            q.addBindValue(v);
        if (!q.exec())
            qFatal("%s", qPrintable(q.lastError().text()));
    };
    db.transaction();
    exec("insert into albums (id, name, created_at, updated_at) values ('al', 'A', 1, 1)", {});
    for (int i = 0; i < kPosts; ++i) {
        const QString id =
            QUuid::createUuidV5(QUuid(), QString::number(i)).toString(QUuid::WithoutBraces);
        const QString remote = QString::number(1000 + i);
        exec("insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, source, "
             "remote_id, retention_state) values (?, ?, 1, ?, ?, 'gelbooru', ?, 'kept')",
             {id, id, i, id + "-s", remote});
        exec("insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) "
             "values (?, ?, ?, 'gelbooru', ?, 1)",
             {id + "-s", id, R"({"rating":"general","tags":["cat"],"fileUrl":"https://x/a.png"})", remote});
        exec("insert into favorites (item_id, favorited_at) values (?, ?)", {id, i});
        exec("insert into album_items (album_id, item_id, added_at) values ('al', ?, ?)", {id, i});
    }
    if (!db.commit())
        qFatal("commit");
}

QStringList order(QSqlDatabase &db, SearchSpec::Scope scope, qint64 seed, int offset = 0, int limit = -1)
{
    SearchSpec spec;
    spec.scope = scope;
    if (scope == SearchSpec::Scope::Album)
        spec.albumId = "al";
    spec.sort = "Random";
    spec.seed = seed;
    spec.offset = offset;
    spec.limit = limit;
    QStringList ids;
    for (const library::SavedRow &row : library::searchItems(db, spec).rows)
        ids.append(row.id);
    return ids;
}

/// How many posts are followed by the same post in both orders.
int sharedNeighbors(const QStringList &a, const QStringList &b)
{
    QHash<QString, QString> next;
    for (int i = 0; i + 1 < a.size(); ++i)
        next.insert(a[i], a[i + 1]);
    int shared = 0;
    for (int i = 0; i + 1 < b.size(); ++i)
        shared += next.value(b[i]) == b[i + 1];
    return shared;
}
} // namespace

class TstCollectionRandom : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        m_tb.backend->db().runBlocking([](QSqlDatabase &db) { fill(db); });
    }

    void anotherSeedIsAnotherOrder_data() { scopes(); }
    void anotherSeedIsAnotherOrder()
    {
        QFETCH(SearchSpec::Scope, scope);
        m_tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QList<QStringList> orders;
            QSet<QString> first;
            for (const qint64 seed : {0, 1, 2, 3, 42, 5000, 10'000}) {
                const QStringList ids = order(db, scope, seed);
                QCOMPARE(ids.size(), kPosts);
                QCOMPARE(QSet<QString>(ids.cbegin(), ids.cend()).size(), kPosts); // each once
                for (const QStringList &other : std::as_const(orders)) {
                    // Chance alone leaves about one pair of neighbors together.
                    const int shared = sharedNeighbors(other, ids);
                    QVERIFY2(shared < 10, qPrintable(QString("seed %1: %2 of %3 neighbors are the same")
                                                         .arg(seed).arg(shared).arg(kPosts - 1)));
                }
                orders.append(ids);
                first.insert(ids.first());
            }
            QVERIFY(first.size() > 4);
        });
    }

    void theSameSeedIsTheSameOrder_data() { scopes(); }
    void theSameSeedIsTheSameOrder()
    {
        QFETCH(SearchSpec::Scope, scope);
        QStringList before, again, reader, elsewhere;
        m_tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            before = order(db, scope, 42);
            again = order(db, scope, 42);
        });
        QCOMPARE(before.size(), kPosts);
        QCOMPARE(again, before);
        bool done = false;
        m_tb.backend->db().read([&](QSqlDatabase &db) { reader = order(db, scope, 42); }, this,
                                [&] { done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(reader, before);
        // Another library with the same items, as after a restart.
        TestBackend other;
        other.backend->db().runBlocking([&](QSqlDatabase &db) {
            fill(db);
            elsewhere = order(db, scope, 42);
        });
        QCOMPARE(elsewhere, before);
    }

    void pagesJoinToTheWholeOrder_data() { scopes(); }
    void pagesJoinToTheWholeOrder()
    {
        QFETCH(SearchSpec::Scope, scope);
        m_tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            for (const qint64 seed : {7, 8}) {
                QStringList pages;
                for (int from = 0; from < kPosts; from += 40)
                    pages += order(db, scope, seed, from, 40);
                QCOMPARE(pages, order(db, scope, seed));
            }
        });
    }

    // Removing a post leaves the others in their order (the page patches it out, no reload).
    void aRemovedPostLeavesTheRestInOrder()
    {
        TestBackend tb;
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            fill(db);
            QStringList ids = order(db, SearchSpec::Scope::Favorites, 9);
            const QString gone = ids.takeAt(100);
            QSqlQuery q(db);
            q.prepare("delete from favorites where item_id = ?");
            q.addBindValue(gone);
            QVERIFY(q.exec());
            QCOMPARE(order(db, SearchSpec::Scope::Favorites, 9), ids);
        });
    }

private:
    static void scopes()
    {
        QTest::addColumn<SearchSpec::Scope>("scope");
        QTest::newRow("favorites") << SearchSpec::Scope::Favorites;
        QTest::newRow("album") << SearchSpec::Scope::Album;
    }
    TestBackend m_tb;
};

QTEST_MAIN(TstCollectionRandom)
#include "tst_collectionrandom.moc"
