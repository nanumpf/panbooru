// Performance budget checks (docs/NATIVE-PLAN.md section 14) on synthetic data: no network, no
// user library. Not part of the default ctest run (label "bench"):
//
//   ctest --preset bench            (or ./build/dev/tests/bench_library)
//
// Prints one line per measurement with its budget. Over-budget results warn instead of failing,
// because timings depend on the machine; run on the target hardware to judge them.

#include "backend/library/itemservice.h"
#include "backend/media/derivativeservice.h"
#include "core/justify.h"
#include "mediatestutil.h"
#include "svccall.h"

#include <QtTest>

using namespace panbooru::backend;
using Svc = panbooru::backend::DerivativeService;
using namespace mt;

namespace
{
constexpr int kItems = 10'000;
constexpr int kImages = 40;

void report(const char *what, double ms, double budgetMs, const QString &detail = {})
{
    const bool over = budgetMs > 0 && ms > budgetMs;
    const QString line = QStringLiteral("%1: %2 ms%3%4")
                             .arg(QLatin1String(what), -34)
                             .arg(ms, 9, 'f', 2)
                             .arg(budgetMs > 0 ? QStringLiteral("  (budget %1 ms)").arg(budgetMs) : QString())
                             .arg(detail.isEmpty() ? QString() : QStringLiteral("  ") + detail);
    if (over)
        qWarning().noquote() << "OVER BUDGET" << line;
    else
        qInfo().noquote() << line;
}

/// kItems favorites with varied tags and sizes, in one transaction.
void seedLibrary(Backend &b)
{
    b.db().runBlocking([](QSqlDatabase &c) {
        c.transaction();
        QSqlQuery item(c), snap(c), fav(c);
        item.prepare("insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
                     "source, remote_id, retention_state) values (?, ?, 1, ?, ?, 'gelbooru', ?, 'kept')");
        snap.prepare("insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) "
                     "values (?, ?, ?, 'gelbooru', ?, ?)");
        fav.prepare("insert into favorites (item_id, favorited_at) values (?, ?)");
        const QStringList pool{"solo", "1girl", "landscape", "cat", "sky", "night", "city", "forest",
                               "smile", "long_hair", "short_hair", "dress", "rain", "flower"};
        for (int i = 0; i < kItems; ++i) {
            const QString id = QStringLiteral("item-%1").arg(i);
            const QString rid = QString::number(10'000'000 + i);
            QJsonArray tags;
            for (int t = 0; t < 6; ++t)
                tags.append(pool.at((i * 5 + t * 3) % pool.size())); // every tag, varied mixes
            const QJsonObject s{{"source", "gelbooru"}, {"remoteId", rid}, {"tags", tags},
                                {"width", 600 + (i % 7) * 200}, {"height", 500 + (i % 5) * 250},
                                {"rating", "general"}, {"score", i % 300},
                                {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/" + rid + ".png"}};
            item.addBindValue(id);
            item.addBindValue(id);
            item.addBindValue(1'700'000'000'000LL + i);
            item.addBindValue(id + "-s");
            item.addBindValue(rid);
            MUST(item.exec());
            snap.addBindValue(id + "-s");
            snap.addBindValue(id);
            snap.addBindValue(QString::fromUtf8(QJsonDocument(s).toJson(QJsonDocument::Compact)));
            snap.addBindValue(rid);
            snap.addBindValue(1'700'000'000'000LL);
            MUST(snap.exec());
            fav.addBindValue(id);
            fav.addBindValue(1'700'000'000'000LL + i);
            MUST(fav.exec());
        }
        MUST(c.commit());
    });
}
} // namespace

class BenchLibrary : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    QString path(const QString &name) const { return m_dir.path() + "/" + name; }

private slots:
    void justifiedLayoutOf10kPosts()
    {
        QList<panbooru::core::JustifiedItem> items;
        for (int i = 0; i < kItems; ++i)
            items.append({QString::number(i), 600.0 + (i % 7) * 200, 500.0 + (i % 5) * 250});
        QElapsedTimer t;
        t.start();
        int rows = 0;
        for (int run = 0; run < 10; ++run)
            rows = int(panbooru::core::justifyRows(items, 1600, 190).size());
        report("justify 10k posts (1600 px wide)", t.nsecsElapsed() / 1e6 / 10, 16,
               QStringLiteral("%1 rows").arg(rows));
    }

    void favoritesPageOver10kItems()
    {
        Env env(path("lib"), false);
        seedLibrary(*env.backend);
        for (const auto &[query, sort] : {std::pair{QString(), QString("Newest")},
                                          std::pair{QString("cat sky"), QString("Highest score")},
                                          std::pair{QString("-rain solo"), QString("Random")}}) {
            QElapsedTimer t;
            t.start();
            const Result r = svc::favoritesPage(*env.backend, query, sort);
            const double ms = t.nsecsElapsed() / 1e6;
            QVERIFY(r.ok);
            report(qPrintable("favorites page 10k, q='" + query + "'"), ms, 250,
                   QStringLiteral("%1 posts").arg(r.data.toObject().value("favorites").toArray().size()));
        }
    }

    void coldStartOn10kLibrary()
    {
        // The library from the previous test; opening it again is the backend's share of a cold start.
        QElapsedTimer t;
        t.start();
        Env env(path("lib"), false);
        report("backend open on 10k library (warm)", t.nsecsElapsed() / 1e6, 1000);
    }

    void thumbnailsAndCacheHits()
    {
        Env env(path("media"), false);
        QStringList refs;
        for (int i = 0; i < kImages; ++i) {
            const QString item = env.seedItem("https://img3.gelbooru.com/images/aa/bb/" + QString::number(i) + ".png");
            env.storeOriginal(item, encode(gradient(2000 + i, 1500), "png"), "png");
            refs.append(MediaRef::item(item));
        }
        auto derive = [&](const QString &ref) {
            Svc::Result out;
            bool done = false;
            Svc::Request req;
            req.ref = ref;
            req.recipe = Recipe::Thumb;
            env.svc<Svc>()->request(req, env.backend.get(), [&](const Svc::Result &r) {
                out = r;
                done = true;
            });
            QElapsedTimer limit;
            limit.start();
            while (!done && limit.elapsed() < 30000) // tight: waitFor polls in 10 ms steps
                QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 1);
            return out;
        };
        // All at once, as a gallery asks for a screenful: wall time per thumbnail.
        QElapsedTimer t;
        t.start();
        int pending = int(refs.size());
        for (const QString &ref : refs) {
            Svc::Request req;
            req.ref = ref;
            req.recipe = Recipe::Thumb;
            env.svc<Svc>()->request(req, env.backend.get(), [&](const Svc::Result &r) {
                MUST(r.ok);
                --pending;
            });
        }
        QVERIFY(waitFor([&] { return pending == 0; }, 120000));
        report("thumbnail from 2000x1500 original", t.nsecsElapsed() / 1e6 / refs.size(), 0,
               QStringLiteral("wall time each, %1 in parallel").arg(refs.size()));
        // Cached: the derivative exists on disk.
        t.restart();
        for (const QString &ref : refs)
            QVERIFY(derive(ref).ok);
        report("thumbnail cache hit (backend)", t.nsecsElapsed() / 1e6 / refs.size(), 2);
    }
};

QTEST_GUILESS_MAIN(BenchLibrary)
#include "bench_library.moc"
