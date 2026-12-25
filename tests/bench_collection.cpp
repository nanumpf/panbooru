// Time to show a collection in the real CollectionView. Not part of the default ctest run (label
// "bench"):
//
//   ctest --preset bench -R bench_collection     (or ./build/dev/tests/bench_collection)
//
// Favorites shaped like a real library (35 tags per post, cached tag categories, stored originals;
// no media files, no network). Prints, per library size and query, the time from the load to the
// grid holding the posts, how much of it the backend takes, and the longest time the GUI thread
// was blocked in one go (a frame at 120 Hz is 8.3 ms). The median of several loads.

#include "apibridge.h"
#include "appcontext.h"
#include "backend/library/itemservice.h"
#include "mediatestutil.h"
#include "svccall.h"

#include <QtTest>

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>

#include <algorithm>
#include <cstdio>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using namespace panbooru::backend;
using namespace mt;

namespace
{
constexpr int kRuns = 7;
constexpr int kTags = 35;
constexpr int kVocabulary = 6000;

constexpr const char *kScene = R"(import QtQuick
import Panbooru
Item {
    width: 1600; height: 1000
    property alias view: view
    Component.onCompleted: Router.go("favorites", {})
    CollectionView { id: view; anchors.fill: parent; kind: "favorites" }
}
)";

/// `count` favorites in one transaction. Tag 0 is on every post, tag 1 on every second one, the
/// others spread over the vocabulary.
void seedFavorites(Backend &b, int count)
{
    b.db().runBlocking([count](QSqlDatabase &c) {
        c.transaction();
        QSqlQuery item(c), snap(c), fav(c), media(c), tag(c);
        media.prepare("insert into media_objects (id, state) values (?, 'ready')");
        item.prepare("insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, "
                     "source, remote_id, retention_state, media_id, posted_at) "
                     "values (?, ?, 1, ?, ?, 'gelbooru', ?, 'kept', ?, ?)");
        snap.prepare("insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) "
                     "values (?, ?, ?, 'gelbooru', ?, ?)");
        fav.prepare("insert into favorites (item_id, favorited_at) values (?, ?)");
        tag.prepare("insert into source_tags (source, name, category, fetched_at) "
                    "values ('gelbooru', ?, 'general', 1)");
        const auto bind = [](QSqlQuery &q, const QVariantList &values) {
            for (const QVariant &v : values)
                q.addBindValue(v);
            MUST(q.exec());
        };
        const auto tagName = [](int n) { return QStringLiteral("some_tag_name_%1").arg(n); };
        for (int n = 0; n < kVocabulary; ++n)
            bind(tag, {tagName(n)});
        for (int i = 0; i < count; ++i) {
            const QString id = QUuid::createUuidV5(QUuid(), QString::number(i)).toString(QUuid::WithoutBraces);
            const QString rid = QString::number(10'000'000 + i);
            const qint64 posted = 1'600'000'000'000LL + i * 60'000LL;
            QJsonArray tags{tagName(0)};
            if (i % 2)
                tags.append(tagName(1));
            while (tags.size() < kTags)
                tags.append(tagName(2 + int((i * 131LL + tags.size() * 977LL) % (kVocabulary - 2))));
            const QString md5 = QString::fromLatin1(
                QCryptographicHash::hash(rid.toLatin1(), QCryptographicHash::Md5).toHex());
            const QJsonObject s{{"source", "gelbooru"}, {"remoteId", rid}, {"tags", tags},
                                {"width", 600 + (i % 7) * 200}, {"height", 500 + (i % 5) * 250},
                                {"fileUrl", "https://img3.gelbooru.com/images/aa/bb/" + md5 + ".png"},
                                {"rating", "general"}, {"score", i % 300}, {"postedAt", double(posted)}};
            bind(media, {"m-" + id});
            bind(item, {id, id, 1'700'000'000'000LL + i, id + "-s", rid, "m-" + id, posted});
            bind(snap, {id + "-s", id, QString::fromUtf8(QJsonDocument(s).toJson(QJsonDocument::Compact)),
                        rid, 1'700'000'000'000LL});
            bind(fav, {id, 1'700'000'000'000LL + i});
        }
        MUST(c.commit());
    });
}

double median(QList<double> values)
{
    std::sort(values.begin(), values.end());
    return values.at(values.size() / 2);
}
} // namespace

class BenchCollection : public QObject
{
    Q_OBJECT
    QTemporaryDir m_settings;

private slots:
    void initTestCase()
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    void favorites_data()
    {
        QTest::addColumn<int>("count");
        for (int n : {300, 1000, 10'000})
            QTest::addRow("%d posts", n) << n;
    }

    void favorites()
    {
        QFETCH(int, count);
        QTemporaryDir dir;
        Env env(dir.filePath("lib"), false);
        seedFavorites(*env.backend, count);

        ApiBridge bridge(env.backend.get());
        panbooru::app::AppContext context(env.backend.get(), &bridge);
        QQmlEngine engine;
        panbooru::app::AppContext::attach(&engine, &context);
        QQuickWindow window;
        window.resize(1600, 1000);
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl::fromLocalFile(dir.filePath("bench.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *host = qobject_cast<QQuickItem *>(root.get());
        host->setParentItem(window.contentItem());
        window.show();
        auto *view = root->property("view").value<QQuickItem *>();
        QVERIFY(view);
        const auto shownPosts = [&] {
            auto *gallery = view->property("galleryItem").value<QQuickItem *>();
            auto *rows = gallery ? gallery->property("rows").value<QObject *>() : nullptr;
            return rows ? rows->property("postCount").toInt() : -1;
        };
        QTRY_COMPARE(shownPosts(), count);
        QTest::qWait(200);

        struct Case {
            const char *label;
            QString query;
            QString sort;
            int matches;
        };
        const QList<Case> cases{{"all", "", "Date added", count},
                                {"one tag", "some_tag_name_1", "Date added", count / 2},
                                {"all, by score", "", "Highest score", count},
                                {"all, random", "", "Random", count}};
        for (const Case &c : cases) {
            QList<double> total, backend, stall;
            for (int run = 0; run < kRuns; ++run) {
                QElapsedTimer timer;
                timer.start();
                const Result r = svc::favoritesPage(*env.backend, c.query, c.sort);
                backend << timer.nsecsElapsed() / 1e6;
                QVERIFY(r.ok);

                QSignalSpy loaded(view, SIGNAL(postsChanged()));
                double longest = 0;
                timer.restart();
                QMetaObject::invokeMethod(view, "load", Q_ARG(QVariant, c.query), Q_ARG(QVariant, c.sort));
                while (loaded.isEmpty() && timer.elapsed() < 30'000) {
                    QElapsedTimer step;
                    step.start();
                    QCoreApplication::processEvents();
                    longest = std::max(longest, step.nsecsElapsed() / 1e6);
                }
                total << timer.nsecsElapsed() / 1e6;
                stall << longest;
                QCOMPARE(shownPosts(), c.matches);
                QTest::qWait(30);
            }
            std::printf("collection %6d posts, %-14s: shown after %7.1f ms   backend %7.1f ms   GUI blocked %7.1f ms\n",
                        count, c.label, median(total), median(backend), median(stall));
            std::fflush(stdout);
        }
        host->setParentItem(nullptr);
    }
};

QTEST_MAIN(BenchCollection)
#include "bench_collection.moc"
