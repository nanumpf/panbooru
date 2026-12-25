#include "backend/source/booruregistry.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "workspacecontroller.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

namespace
{
QVariantList posts(int from, int count)
{
    QVariantList out;
    for (int i = from; i < from + count; ++i)
        out.append(QVariantMap{{"id", QString::number(i)},
                               {"mediaRef", QStringLiteral("r:%1").arg(i, 32, 10, QLatin1Char('0'))},
                               {"width", 400},
                               {"height", 300},
                               {"tags", QStringList{"cat", "sky"}},
                               {"rating", "general"}});
    return out;
}
} // namespace

/// The checkpoint is built, checked and serialized off the GUI thread when it is written; these
/// check that what reaches the database is still everything the controller was told.
class TstWorkspaceController : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

    /// Post ids of every view in the stored checkpoint, by view query.
    static QMap<QString, QStringList> stored(TestBackend &tb)
    {
        QString text;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select checkpoint from workspaces");
            if (q.next())
                text = q.value(0).toString();
        });
        QMap<QString, QStringList> out;
        const QJsonObject checkpoint = QJsonDocument::fromJson(text.toUtf8()).object();
        for (const QJsonValue &view : checkpoint.value("views").toArray()) {
            QStringList ids;
            for (const QJsonValue &post : view.toObject().value("posts").toArray())
                ids.append(post.toObject().value("id").toString());
            out.insert(view.toObject().value("query").toString(), ids);
        }
        return out;
    }

    /// The stored checkpoint's views, by view query.
    static QMap<QString, QJsonObject> storedViews(TestBackend &tb)
    {
        QString text;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.exec("select checkpoint from workspaces");
            if (q.next())
                text = q.value(0).toString();
        });
        QMap<QString, QJsonObject> out;
        for (const QJsonValue &view :
             QJsonDocument::fromJson(text.toUtf8()).object().value("views").toArray())
            out.insert(view.toObject().value("query").toString(), view.toObject());
        return out;
    }

    static bool addBooru(TestBackend &tb, const QString &id)
    {
        for (const auto &profile : panbooru::core::knownBoorus())
            if (profile.id == id)
                return runOn(*tb.backend, &panbooru::backend::BooruRegistry::add, profile,
                             QByteArray())
                    .ok;
        return false;
    }

    static QString booruOf(const WorkspaceController &workspace, const QString &viewId)
    {
        return workspace.viewById(viewId).value("booru").toString();
    }

    static bool open(WorkspaceController &workspace)
    {
        workspace.createWorkspace("Test", false);
        return QTest::qWaitFor([&] { return workspace.phase() == "ready"; }, 5000);
    }

private slots:
    void initTestCase()
    {
        // Keep WorkspaceController's "last workspace" out of the user's settings.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void appendedPostsAreWritten()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        workspace.newView("cat");
        workspace.storePosts(posts(0, 20));
        workspace.appendPosts(posts(20, 20));
        workspace.flushCheckpoint();
        QTRY_COMPARE(stored(tb).value("cat").size(), 40);
        QCOMPARE(stored(tb).value("cat").first(), QString("0"));
        QCOMPARE(stored(tb).value("cat").last(), QString("39"));
    }

    // G31: after a restart the posts of a safe workspace's views load their images again: those of
    // an open view, and those of a closed one that is reopened.
    void reopenedViewLoadsItsImagesAfterRestart()
    {
        using namespace panbooru::backend;
        TestBackend tb;
        QString id, openView, closedView;
        {
            WorkspaceController workspace(tb.backend.get());
            workspace.createWorkspace("Safe", true);
            QTRY_COMPARE(workspace.phase(), QString("ready"));
            id = workspace.currentId();
            const auto show = [&](const QString &query, int post) {
                const QString view = workspace.newView(query);
                QVariantList list = posts(post, 1);
                QVariantMap map = list.first().toMap();
                for (const char *key : {"mediaRef", "previewRef"})
                    map.insert(key, tb.backend->remoteMedia().remember(QUrl(
                                        QStringLiteral("https://img3.gelbooru.com/%1/%2.png")
                                            .arg(QLatin1String(key), query))));
                workspace.storePosts({map});
                return view;
            };
            openView = show("cat", 1);
            closedView = show("sky", 2);
            workspace.removeView(closedView);
            workspace.closeForQuit();
        }
        const DataPaths paths = tb.backend->paths();
        tb.backend.reset();
        tb.backend = std::make_unique<Backend>(paths);
        QVERIFY(tb.backend->open());
        waitForBoorus(*tb.backend);

        WorkspaceController workspace(tb.backend.get());
        workspace.openWorkspace(id);
        QTRY_COMPARE(workspace.phase(), QString("ready"));
        QVERIFY(tb.backend->safeMode());
        QCOMPARE(workspace.reopenClosed().value("id").toString(), closedView);
        for (const QString &view : {openView, closedView}) {
            const QVariantList shown = workspace.postsFor(view);
            QCOMPARE(shown.size(), 1);
            for (const char *key : {"mediaRef", "previewRef"}) {
                const QString ref = shown.first().toMap().value(key).toString();
                QVERIFY(tb.backend->remoteMedia().url(ref).isValid());
                // What the media layer asks before it serves a remote ref in a safe workspace.
                QVERIFY2(tb.backend->ratings().isSafeRef(ref),
                         qPrintable(QStringLiteral("%1 of the %2 view is refused")
                                        .arg(QLatin1String(key),
                                             view == openView ? "open" : "reopened")));
            }
        }
    }

    // A Multi-Booru feed writes to its own view, whichever is active.
    void viewPostsAreWrittenById()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString feed = workspace.newView("cat");
        workspace.storePosts(posts(0, 3));
        workspace.rememberPostFileSize("1", 77);
        const QString active = workspace.newView("sky");
        workspace.storePosts(posts(0, 2));
        const QVariantList before = workspace.postsFor(active);
        QSignalSpy changed(&workspace, &WorkspaceController::postsChanged);

        workspace.appendViewPosts(feed, posts(2, 2)); // "2" is there already
        QCOMPARE(workspace.postCount(feed), 4);
        QVariantMap better = posts(1, 1).first().toMap();
        better.insert("actId", "safebooru.org:9");
        QVariantMap unknown = better;
        unknown.insert("id", "99");
        workspace.updateViewPosts(feed, {better, unknown});
        QCOMPARE(workspace.postCount(feed), 4);
        QCOMPARE(workspace.postAt(feed, 1).value("id").toString(), QString("1"));
        QCOMPARE(workspace.postAt(feed, 1).value("actId").toString(), QString("safebooru.org:9"));
        QCOMPARE(workspace.postAt(feed, 1).value("fileSize").toDouble(), 77.0);
        workspace.updateViewPosts(feed, {unknown});
        workspace.clearViewPosts(feed);
        QCOMPARE(workspace.postCount(feed), 0);
        workspace.clearViewPosts(feed);
        QCOMPARE(workspace.postsFor(active), before);
        QCOMPARE(changed.count(), 3);
        for (const auto &args : changed)
            QCOMPARE(args.first().toString(), feed);
    }

    void changesDuringAWriteAreWrittenNext()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        workspace.newView("sky");
        workspace.storePosts(posts(0, 20));
        workspace.flushCheckpoint(); // a write is now being built on a pool thread
        workspace.appendPosts(posts(20, 20));
        workspace.newView("rain");
        workspace.storePosts(posts(100, 5));
        workspace.flushCheckpoint();
        QTRY_COMPARE(stored(tb).value("sky").size(), 40);
        QTRY_COMPARE(stored(tb).value("rain").size(), 5);
    }

    // A restored post of another booru is recognized as saved without searching again: its md5
    // goes back to the hash registry when the checkpoint is applied.
    void restoredPostsRememberTheirMd5()
    {
        TestBackend tb;
        const QString md5 = "44b684d3e13469bfcaefe087bf43983c";
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString id = workspace.currentId();
        workspace.newView("cat");
        QVariantList list = posts(0, 2);
        QVariantMap post = list.first().toMap();
        post.insert("id", "safebooru.org:5");
        post.insert("md5", md5);
        list.replace(0, post);
        // A Multi-Booru tile: saves and lookups ask by `actId`, and the file may have been saved
        // under any copy's key.
        const QString tileMd5 = "0123456789abcdef0123456789abcdef";
        QVariantMap tile = list.last().toMap();
        tile.insert("id", "safebooru.org:6");
        tile.insert("actId", "606");
        tile.insert("md5", tileMd5);
        tile.insert("copies",
                    QVariantList{QVariantMap{{"id", "606"}, {"booru", "gelbooru"}},
                                 QVariantMap{{"id", "safebooru.org:6"}, {"booru", "safebooru.org"}},
                                 QVariantMap{{"id", "tbib.org:66"}, {"booru", "tbib.org"}}});
        list.replace(1, tile);
        // Acted on by another key, without a list of copies.
        QVariantMap bare = posts(2, 1).first().toMap();
        bare.insert("id", "safebooru.org:8");
        bare.insert("actId", "808");
        bare.insert("md5", "ffffffffffffffffffffffffffffffff");
        list.append(bare);
        workspace.storePosts(list);
        workspace.flushCheckpoint();
        QTRY_COMPARE(stored(tb).value("cat").size(), 3);
        QCOMPARE(storedViews(tb).value("cat").value("posts").toArray().first().toObject()
                     .value("md5").toString(),
                 md5);
        QVERIFY(tb.backend->postHashes().md5("safebooru.org:5").isEmpty());

        workspace.switchWorkspace();
        QTRY_COMPARE(workspace.phase(), QString("picker"));
        workspace.openWorkspace(id);
        QTRY_COMPARE(workspace.phase(), QString("ready"));
        QCOMPARE(tb.backend->postHashes().md5("safebooru.org:5"), md5);
        for (const char *key : {"safebooru.org:6", "606", "tbib.org:66"})
            QCOMPARE(tb.backend->postHashes().md5(key), tileMd5);
        QCOMPARE(tb.backend->postHashes().md5("808"), QString(32, 'f'));
    }

    void closedViewsComeBackWithTheirPosts()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString first = workspace.activeId();
        workspace.newView("cat");
        workspace.storePosts(posts(0, 10));
        const QString cat = workspace.activeId();
        workspace.chooseView(first);
        workspace.removeView(cat);
        QCOMPARE(workspace.closedCount(), 1);
        QCOMPARE(workspace.reopenClosed().value("kind").toString(), QString("view"));
        workspace.flushCheckpoint();
        QTRY_COMPARE(stored(tb).value("cat").size(), 10);
        QCOMPARE(workspace.closedCount(), 0);
    }

    // G123: closed tabs do not keep the workspace from being saved. The notice asks to search again
    // in the longest views, which does not reach them, and nothing in the app empties their list.
    void closedLongTabsDoNotStopSaving()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        QSignalSpy notices(&workspace, &WorkspaceController::notice);
        QStringList tags;
        for (int i = 0; i < 40; ++i)
            tags.append(QStringLiteral("a_tag_of_usual_size_%1").arg(i));
        QVariantList many = posts(0, 900);
        for (QVariant &post : many) {
            QVariantMap map = post.toMap();
            map.insert("tags", tags);
            post = map;
        }
        for (int i = 0; i < 10; ++i) {
            const QString id = workspace.newView(QStringLiteral("long_%1").arg(i));
            workspace.storePosts(many);
            workspace.removeView(id);
        }
        workspace.newView("last");
        workspace.storePosts(posts(0, 5));
        workspace.flushCheckpoint();
        QTRY_VERIFY(stored(tb).contains("last") || !notices.isEmpty());
        QCOMPARE(notices.value(0).value(0).toString(), QString());
        QVERIFY(!workspace.saveFailed());
        QCOMPARE(stored(tb).value("last").size(), 5);
        // As many closed views as fit stay, the last closed ones; this session still has them all.
        QString text;
        tb.backend->db().runBlocking([&text](QSqlDatabase &db) {
            QSqlQuery q("select checkpoint from workspaces", db);
            if (q.next())
                text = q.value(0).toString();
        });
        QVERIFY(text.contains("long_9"));
        QVERIFY(!text.contains("long_0"));
        QCOMPARE(workspace.closedCount(), 10);
    }

    // Shell drops its forward steps on historyChanged, so scrolling or opening a post must not
    // announce a history that stayed the same.
    void historyIsAnnouncedOnlyWhenItChanged()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        workspace.replaceTag("cat");
        workspace.storePosts(posts(0, 5));
        QSignalSpy changed(&workspace, &WorkspaceController::historyChanged);
        workspace.showPost("1");
        workspace.hideViewer();
        workspace.rememberGalleryScroll(100);
        QCOMPARE(changed.count(), 0);
        workspace.replaceTag("dog"); // nothing to go forward to, before and after
        QCOMPARE(changed.count(), 1);
        workspace.back();
        QCOMPARE(changed.count(), 2);
        workspace.forward();
        QCOMPARE(changed.count(), 3);
        workspace.switchWorkspace();
        QTRY_VERIFY(changed.count() > 3);
    }

    // A saved search opens as it was saved, in a new view.
    void savedSearchOpensInANewView()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QVariantMap exploration{{"query", "cat"},
                                      {"rating", QStringList{"General"}},
                                      {"media", QStringList{"Videos"}},
                                      {"sort", "Oldest"},
                                      {"postedFrom", "2024-01-02"},
                                      {"postedTo", ""},
                                      {"booru", "gelbooru"},
                                      {"multi", true},
                                      {"leftOut", QStringList{"rule34.xxx"}}};
        const QString before = workspace.activeId();
        const QString id = workspace.openSavedSearch(exploration);
        QVERIFY(id != before);
        QCOMPARE(workspace.activeId(), id);
        const QVariantMap view = workspace.activeViewMap();
        QCOMPARE(view.value("query").toString(), "cat");
        QCOMPARE(view.value("multi").toBool(), true);
        QCOMPARE(view.value("leftOut").toStringList(), QStringList{"rule34.xxx"});
        QCOMPARE(view.value("applied").toMap(),
                 (QVariantMap{{"query", "cat"},
                              {"rating", QVariantList{"General"}},
                              {"media", QVariantList{"Videos"}},
                              {"sort", "Oldest"},
                              {"postedFrom", "2024-01-02"}}));
    }

    // G59: Back never writes another view's query into the active view: the search open there stays
    // (docs/spec/Panbooru-Specification.md 4.3: each history entry identifies its view).
    void backLeavesTheOtherViewsSearch_data()
    {
        QTest::addColumn<bool>("close");
        QTest::newRow("switched") << false;
        QTest::newRow("closed") << true;
    }
    void backLeavesTheOtherViewsSearch()
    {
        QFETCH(bool, close);
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString cat = workspace.newView("cat");
        workspace.storePosts(posts(0, 20));
        const QString other = workspace.newView("bird");
        workspace.replaceTag("dog");
        if (close)
            workspace.removeView(other);
        else
            workspace.chooseView(cat);
        QCOMPARE(workspace.activeId(), cat);
        workspace.back();
        QCOMPARE(workspace.viewById(cat).value("query").toString(), QString("cat"));
    }

    void movedViewsKeepTheirRowsAndOrder()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        workspace.newView("a");
        workspace.newView("b");
        workspace.newView("c");
        const auto queries = [&] {
            QStringList out;
            for (const auto &view : workspace.navigation().views)
                out.append(view.query);
            return out;
        };
        const QStringList start = queries();
        QCOMPARE(start.mid(0, 3), (QStringList{"c", "b", "a"}));
        const QString active = workspace.activeId();
        const QString aId = workspace.navigation().views.at(2).id;

        QAbstractItemModel *model = workspace.views();
        QSignalSpy resets(model, &QAbstractItemModel::modelReset);
        QSignalSpy moves(model, &QAbstractItemModel::rowsMoved);

        workspace.moveView(aId, 0);
        QCOMPARE(queries().mid(0, 3), (QStringList{"a", "c", "b"}));
        workspace.moveView(aId, 2);
        QCOMPARE(queries().mid(0, 3), (QStringList{"c", "b", "a"}));
        workspace.moveView(aId, 99); // clamped to the end
        QCOMPARE(queries().last(), QString("a"));
        workspace.moveView("missing", 0);
        workspace.moveView(aId, -5); // clamped to the front
        QCOMPARE(queries().first(), QString("a"));

        QCOMPARE(resets.size(), 0);
        QCOMPARE(moves.size(), 4);
        QCOMPARE(workspace.activeId(), active);
        for (int row = 0; row < model->rowCount(); ++row)
            QCOMPARE(model->index(row, 0).data(WorkspaceViewsModel::QueryRole).toString(),
                     queries().at(row));
    }

    /// A reset would rebuild every sidebar row and scroll the list back to the top.
    void openedAndClosedViewsInsertAndRemoveOneRow()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        workspace.newView("a");
        workspace.newView("b");
        const QString b = workspace.activeId();
        workspace.newView("c");

        QAbstractItemModel *model = workspace.views();
        QSignalSpy resets(model, &QAbstractItemModel::modelReset);
        QSignalSpy inserts(model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removes(model, &QAbstractItemModel::rowsRemoved);

        workspace.newView("d");
        QCOMPARE(inserts.size(), 1);
        QCOMPARE(inserts.first().at(1).toInt(), 0);
        workspace.removeView(b); // not the active one
        workspace.removeView(workspace.activeId());
        QCOMPARE(removes.size(), 2);
        QCOMPARE(removes.at(0).at(1).toInt(), 2);
        QCOMPARE(removes.at(1).at(1).toInt(), 0);

        QCOMPARE(resets.size(), 0);
        QCOMPARE(model->rowCount(), int(workspace.navigation().views.size()));
        for (int row = 0; row < model->rowCount(); ++row)
            QCOMPARE(model->index(row, 0).data(WorkspaceViewsModel::QueryRole).toString(),
                     workspace.navigation().views.at(row).query);
    }

    void newViewsUseTheDefaultBooru()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString gelbooru = workspace.newView("a");
        QCOMPARE(booruOf(workspace, gelbooru), QString("gelbooru"));
        QCOMPARE(workspace.views()->index(0, 0).data(WorkspaceViewsModel::BooruRole).toString(),
                 QString("gelbooru"));

        QVERIFY(addBooru(tb, "safebooru.org"));
        QVERIFY(runOn(*tb.backend, &panbooru::backend::BooruRegistry::setDefault,
                      QString("safebooru.org"))
                    .ok);
        const QString safe = workspace.newView("b");
        QCOMPARE(booruOf(workspace, safe), QString("safebooru.org"));
        QCOMPARE(workspace.activeViewMap().value("booru").toString(), QString("safebooru.org"));
        workspace.startSearch();
        QCOMPARE(workspace.activeViewMap().value("booru").toString(), QString("safebooru.org"));
        // A booru given wins over the default.
        const QString named = workspace.newView("c", false, "gelbooru");
        QCOMPARE(booruOf(workspace, named), QString("gelbooru"));
        QCOMPARE(booruOf(workspace, gelbooru), QString("gelbooru")); // others keep theirs

        // Closing the last view opens a blank one on the default booru.
        while (workspace.viewCount() > 1)
            workspace.removeView(workspace.activeId());
        workspace.removeView(workspace.activeId());
        QCOMPARE(workspace.viewCount(), 1);
        QCOMPARE(workspace.activeViewMap().value("booru").toString(), QString("safebooru.org"));

        // Restored views keep theirs; the checkpoint names only the other booru.
        workspace.newView("d", false, "gelbooru");
        workspace.newView("e");
        workspace.flushCheckpoint();
        QTRY_VERIFY(storedViews(tb).contains("e"));
        QCOMPARE(storedViews(tb).value("e").value("booru").toString(), QString("safebooru.org"));
        QVERIFY(!storedViews(tb).value("d").contains("booru"));
    }

    void branchedViewsInheritTheBooru()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString source = workspace.newView("cat", false, "rule34.xxx");
        const QString branched = workspace.branchTag("dog");
        QVERIFY(!branched.isEmpty());
        QCOMPARE(booruOf(workspace, branched), QString("rule34.xxx"));
        // Tag actions in place keep the view's booru.
        workspace.appendTag("sky");
        QCOMPARE(booruOf(workspace, source), QString("rule34.xxx"));
        // Closed and reopened, a view is still on its booru.
        workspace.removeView(branched);
        QCOMPARE(workspace.reopenClosed().value("id").toString(), branched);
        QCOMPARE(booruOf(workspace, branched), QString("rule34.xxx"));
        // A view of the other booru branches onto its own.
        workspace.setViewBooru(branched, "gelbooru");
        workspace.chooseView(branched);
        QCOMPARE(booruOf(workspace, workspace.branchTag("rain")), QString("gelbooru"));
        QCOMPARE(workspace.views()->index(0, 0).data(WorkspaceViewsModel::BooruRole).toString(),
                 booruOf(workspace, workspace.navigation().views.first().id));
    }

    void multiStateOfAView()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString view = workspace.newView("cat", false, "rule34.xxx");
        // New views are single-booru.
        QCOMPARE(workspace.viewById(view).value("multi").toBool(), false);
        QVERIFY(workspace.viewById(view).value("leftOut").toStringList().isEmpty());
        QVERIFY(workspace.activeViewMap().contains("multi"));

        workspace.setApplied(view, {{"query", "cat"}, {"sort", "Oldest"}, {"fromId", 5}});
        workspace.storeViewPosts(view, {QVariantMap{{"id", "rule34.xxx:1"},
                                                    {"mediaRef", "r:1"},
                                                    {"width", 1},
                                                    {"height", 1},
                                                    {"tags", QStringList{"a"}}}});
        QCOMPARE(workspace.postCount(view), 1);
        workspace.showPost("rule34.xxx:1");
        QSignalSpy multi(&workspace, &WorkspaceController::viewMultiChanged);
        QSignalSpy posts(&workspace, &WorkspaceController::postsChanged);
        QSignalSpy booru(&workspace, &WorkspaceController::viewBooruChanged);
        workspace.setViewMulti(view, true);
        QCOMPARE(multi.count(), 1);
        QCOMPARE(multi.first().first().toString(), view);
        QCOMPARE(posts.count(), 1);
        QCOMPARE(booru.count(), 0);
        const QVariantMap after = workspace.viewById(view);
        QCOMPARE(after.value("multi").toBool(), true);
        QCOMPARE(after.value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(after.value("query").toString(), QString("cat"));
        QCOMPARE(after.value("applied").toMap().value("sort").toString(), QString("Oldest"));
        QVERIFY(!after.value("applied").toMap().contains("fromId"));
        QCOMPARE(after.value("mode").toString(), QString("gallery"));
        QVERIFY(after.value("postId").isNull());
        QCOMPARE(workspace.postCount(view), 0);
        QVERIFY(workspace.resultTagsFor(view).isEmpty());
        QCOMPARE(workspace.resultPage(view, 0, 20), 0);
        // The same value again changes nothing.
        workspace.setViewMulti(view, true);
        QCOMPARE(multi.count(), 1);
        QCOMPARE(posts.count(), 1);
        workspace.setViewMulti("nope", true);
        QCOMPARE(multi.count(), 1);

        // Left-out boorus: normalized, unknown text dropped, same set changes nothing.
        workspace.setViewLeftOut(view, {" Safebooru.ORG ", "bad host", "", "safebooru.org"});
        QCOMPARE(multi.count(), 2);
        QCOMPARE(workspace.viewById(view).value("leftOut").toStringList(),
                 QStringList{"safebooru.org"});
        workspace.setViewLeftOut(view, {"safebooru.org"});
        QCOMPARE(multi.count(), 2);
        workspace.setViewLeftOut(view, {"safebooru.org", "gelbooru"});
        QCOMPARE(workspace.viewById(view).value("leftOut").toStringList(),
                 (QStringList{"safebooru.org", "gelbooru"}));

        // A branched view copies both; a plain one does not carry them.
        workspace.chooseView(view);
        const QString branched = workspace.branchTag("dog");
        QCOMPARE(workspace.viewById(branched).value("multi").toBool(), true);
        QCOMPARE(workspace.viewById(branched).value("leftOut").toStringList(),
                 (QStringList{"safebooru.org", "gelbooru"}));
        const QString fresh = workspace.newView("x");
        QCOMPARE(workspace.viewById(fresh).value("multi").toBool(), false);
        QVERIFY(workspace.viewById(fresh).value("leftOut").toStringList().isEmpty());

        // Closed and reopened, and in the checkpoint.
        workspace.removeView(branched);
        QCOMPARE(workspace.reopenClosed().value("id").toString(), branched);
        QCOMPARE(workspace.viewById(branched).value("multi").toBool(), true);
        QCOMPARE(workspace.viewById(branched).value("leftOut").toStringList(),
                 (QStringList{"safebooru.org", "gelbooru"}));
        workspace.flushCheckpoint();
        QTRY_VERIFY(storedViews(tb).contains("dog"));
        QCOMPARE(storedViews(tb).value("dog").value("multi"), QJsonValue(true));
        QVERIFY(!storedViews(tb).value("x").contains("multi"));
        QVERIFY(!storedViews(tb).value("x").contains("leftOut"));

        workspace.setViewMulti(view, false);
        QCOMPARE(workspace.viewById(view).value("multi").toBool(), false);
        QCOMPARE(multi.count(), 4);
    }

    void postViewsSearchThePostsBooru()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        const QString other = workspace.newPostView("rule34.xxx:5150");
        QCOMPARE(workspace.viewById(other).value("query").toString(), QString("id:5150"));
        QCOMPARE(booruOf(workspace, other), QString("rule34.xxx"));
        const QString gelbooru = workspace.newPostView("5150");
        QCOMPARE(workspace.viewById(gelbooru).value("query").toString(), QString("id:5150"));
        QCOMPARE(booruOf(workspace, gelbooru), QString("gelbooru"));
        QVERIFY(workspace.newPostView("").isEmpty());
    }

    // Bug hunt F10: leaving a workspace must not hand the Explore page (which searches whenever
    // the active view changes while the phase is "ready") a fresh blank view to search.
    void leavingDoesNotAnnounceABlankViewWhileReady()
    {
        TestBackend tb;
        WorkspaceController workspace(tb.backend.get());
        QVERIFY(open(workspace));
        workspace.newView("cat");
        QStringList readyWhileGone; // view ids announced while "ready" but with no workspace
        connect(&workspace, &WorkspaceController::activeViewChanged, this, [&] {
            if (workspace.phase() == QLatin1String("ready") && workspace.currentId().isEmpty())
                readyWhileGone.append(workspace.activeViewMap().value("id").toString());
        });
        workspace.switchWorkspace();
        QTRY_COMPARE(workspace.phase(), QString("picker"));
        QVERIFY2(readyWhileGone.isEmpty(),
                 qPrintable("activeViewChanged in phase ready after leaving, view " +
                            readyWhileGone.join(',')));
    }
};

QTEST_MAIN(TstWorkspaceController)
#include "tst_workspacecontroller.moc"
