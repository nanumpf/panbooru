#include "backend/workspaces/workspaceservice.h"
#include "backendtestutil.h"

#include <QDateTime>
#include <QJsonArray>
#include <QSqlQuery>
#include <QtTest>

using namespace panbooru::backend;

namespace
{
QJsonObject sampleCheckpoint()
{
    return {{"version", 1},
            {"views", QJsonArray{QJsonObject{{"id", "v1"},
                                             {"query", "forest"},
                                             {"sort", "Newest"},
                                             {"posts", QJsonArray{}},
                                             {"postId", QJsonValue::Null},
                                             {"mode", "gallery"},
                                             {"scroll", 0},
                                             {"scrollAnchor", QJsonValue::Null}}}},
            {"activeId", "v1"},
            {"temporaryAlbums", QJsonArray{}},
            {"closed", QJsonArray{}}};
}
} // namespace

class WorkspaceServiceTest : public QObject
{
    Q_OBJECT
private slots:
    void lifecycle()
    {
        TestBackend tb;
        QCOMPARE(tb.run(&WorkspaceService::list).data.toObject()["workspaces"].toArray().size(), 0);
        QCOMPARE(tb.run(&WorkspaceService::create, "  ", false).code, QString("BAD_REQUEST"));

        const Result made = tb.run(&WorkspaceService::create, "  My   space ", false);
        QVERIFY(made.ok);
        const QJsonObject ws = made.data.toObject();
        const QString id = ws["id"].toString();
        QCOMPARE(ws["name"].toString(), "My space");
        QCOMPARE(ws["checkpoint"].toObject()["version"].toInt(), 1);
        QVERIFY(!ws.contains("heldByOther"));

        QVERIFY(tb.run(&WorkspaceService::rename, id, "Renamed").ok);
        QCOMPARE(tb.run(&WorkspaceService::get, id).data.toObject()["name"].toString(), "Renamed");
        QCOMPARE(tb.run(&WorkspaceService::get, "nope").code, QString("NOT_FOUND"));
        QCOMPARE(tb.run(&WorkspaceService::rename, "nope", "x").code, QString("NOT_FOUND"));

        const Result opened = tb.run(&WorkspaceService::open, id);
        QVERIFY(opened.ok);
        QCOMPARE(opened.data.toObject()["id"].toString(), id);

        QVERIFY(tb.run(&WorkspaceService::remove, id).data.toObject()["deleted"].toBool());
        QCOMPARE(tb.run(&WorkspaceService::remove, id).code, QString("NOT_FOUND"));
    }
    void checkpointRoundTripAndOrdering()
    {
        TestBackend tb;
        const QString a = tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        QTest::qWait(5);
        const QString b = tb.run(&WorkspaceService::create, "B", false).data.toObject()["id"].toString();
        auto order = [&] {
            QStringList names;
            const QJsonArray list =
                tb.run(&WorkspaceService::list).data.toObject()["workspaces"].toArray();
            for (const QJsonValue &v : list)
                names << v.toObject()["name"].toString();
            return names;
        };
        QCOMPARE(order(), (QStringList{"B", "A"}));
        QTest::qWait(5);
        QVERIFY(tb.run(&WorkspaceService::open, a).ok);
        QCOMPARE(order(), (QStringList{"A", "B"}));

        const qint64 future = 5000000000000;
        Result put = tb.run(&WorkspaceService::writeCheckpoint, b, future,
                            QJsonValue(sampleCheckpoint()));
        QVERIFY(put.ok);
        QVERIFY(put.data.toObject()["applied"].toBool());
        const QJsonObject got = tb.run(&WorkspaceService::get, b).data.toObject();
        QCOMPARE(got["updatedAt"].toDouble(), double(future));
        QCOMPARE(got["checkpoint"].toObject()["views"].toArray().size(), 1);
        QCOMPARE(got["checkpoint"].toObject()["activeId"].toString(), "v1");

        // An older write is not applied and reports the stored time.
        put = tb.run(&WorkspaceService::writeCheckpoint, b, qint64(1), QJsonValue(sampleCheckpoint()));
        QVERIFY(!put.data.toObject()["applied"].toBool());
        QCOMPARE(put.data.toObject()["updatedAt"].toDouble(), double(future));

        QCOMPARE(tb.run(&WorkspaceService::writeCheckpoint, b, qint64(9), QJsonValue("nope")).code,
                 QString("BAD_REQUEST"));
        QCOMPARE(tb.run(&WorkspaceService::writeCheckpoint, QStringLiteral("zz"), qint64(9),
                        QJsonValue(sampleCheckpoint()))
                     .code,
                 QString("NOT_FOUND"));
    }
    void checkpointWriteNow()
    {
        TestBackend tb;
        const QString id = tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        auto *svc = tb.svc<WorkspaceService>();
        const Result r = svc->writeCheckpointNow(id, 6000000000000, sampleCheckpoint());
        QVERIFY(r.ok);
        QCOMPARE(tb.run(&WorkspaceService::get, id).data.toObject()["updatedAt"].toDouble(),
                 6000000000000.0);
        QCOMPARE(svc->writeCheckpointNow("zz", 1, sampleCheckpoint()).code, QString("NOT_FOUND"));
    }
    void openResolvesCheckpointRefsAfterRestart()
    {
        TestBackend tb;
        const QUrl url("https://img3.gelbooru.com/images/aa/bb/c.png");
        const QString ref = tb.backend->remoteMedia().remember(url);
        QVERIFY(ref.startsWith("r:"));
        QVERIFY(!ref.contains("gelbooru")); // opaque: no URL in what QML holds
        const QString id = tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        QJsonObject checkpoint = sampleCheckpoint();
        QJsonArray views = checkpoint["views"].toArray();
        QJsonObject view = views[0].toObject();
        view["posts"] = QJsonArray{QJsonObject{{"id", "1"}, {"width", 1}, {"height", 1},
                                               {"tags", QJsonArray{"x"}}, {"mediaRef", ref}}};
        views[0] = view;
        checkpoint["views"] = views;
        QVERIFY(tb.run(&WorkspaceService::writeCheckpoint, id, qint64(5000000000000),
                       QJsonValue(checkpoint))
                    .ok);

        // Restart over the same data: the ref is unknown until its workspace opens.
        const DataPaths paths = tb.backend->paths();
        tb.backend.reset();
        tb.backend = std::make_unique<Backend>(paths);
        QVERIFY(tb.backend->open());
        QVERIFY(!tb.backend->remoteMedia().url(ref).isValid());
        QVERIFY(tb.run(&WorkspaceService::open, id).ok);
        QCOMPARE(tb.backend->remoteMedia().url(ref), url);
    }
    // G112: a workspace left alone for longer than the retention keeps the images of its open
    // tabs; the start-up prune only forgets refs that nothing uses.
    void openResolvesCheckpointRefsAfterALongBreak()
    {
        TestBackend tb;
        const QUrl url("https://img3.gelbooru.com/images/aa/bb/c.png");
        const QString ref = tb.backend->remoteMedia().remember(url);
        const QString id = tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        QJsonObject checkpoint = sampleCheckpoint();
        QJsonArray views = checkpoint["views"].toArray();
        QJsonObject view = views[0].toObject();
        view["posts"] = QJsonArray{QJsonObject{{"id", "1"}, {"width", 1}, {"height", 1},
                                               {"tags", QJsonArray{"x"}}, {"mediaRef", ref}}};
        views[0] = view;
        checkpoint["views"] = views;
        QVERIFY(tb.run(&WorkspaceService::writeCheckpoint, id, qint64(5000000000000),
                       QJsonValue(checkpoint))
                    .ok);
        // Last seen a day before the limit.
        int aged = 0;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("update remote_media set seen_at = ? where ref = ?");
            q.addBindValue(QDateTime::currentMSecsSinceEpoch() - RemoteMedia::kRetentionMs -
                           24LL * 60 * 60 * 1000);
            q.addBindValue(ref);
            if (q.exec())
                aged = q.numRowsAffected();
        });
        QCOMPARE(aged, 1);

        const DataPaths paths = tb.backend->paths();
        tb.backend.reset();
        tb.backend = std::make_unique<Backend>(paths);
        QVERIFY(tb.backend->open());
        const Result opened = tb.run(&WorkspaceService::open, id);
        QVERIFY(opened.ok);
        const QJsonObject post = opened.data.toObject()["checkpoint"].toObject()["views"]
                                     .toArray()[0].toObject()["posts"].toArray()[0].toObject();
        QCOMPARE(post["mediaRef"].toString(), ref); // the tab still shows the post
        QCOMPARE(tb.backend->remoteMedia().url(ref), url);
    }
    // G112: also a closed view's posts, and those of items that left the library; nothing else.
    void pruneKeepsOnlyWhatCheckpointsUse()
    {
        TestBackend tb;
        const QString used = tb.backend->remoteMedia().remember(QUrl("https://img3.gelbooru.com/a.png"));
        const QString unused = tb.backend->remoteMedia().remember(QUrl("https://img3.gelbooru.com/b.png"));
        const QString id = tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        QJsonObject checkpoint = sampleCheckpoint();
        QJsonObject view = checkpoint["views"].toArray()[0].toObject();
        view["id"] = "closed-view";
        const auto post = [](const QString &key, const QString &ref) {
            return QJsonObject{{"id", key}, {"width", 1}, {"height", 1},
                               {"tags", QJsonArray{"x"}}, {"mediaRef", ref}};
        };
        view["posts"] = QJsonArray{post("1", used), post("2", "i:item")};
        checkpoint["closed"] = QJsonArray{QJsonObject{{"kind", "view"}, {"view", view}}};
        QVERIFY(tb.run(&WorkspaceService::writeCheckpoint, id, qint64(5000000000000),
                       QJsonValue(checkpoint))
                    .ok);
        QStringList left;
        RemoteMedia::ItemUrls item;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            RemoteMedia::rememberItem(db, "item", "gelbooru", {"https://a/f.png", "https://a/p.jpg"},
                                      now);
            RemoteMedia::rememberItem(db, "other", "gelbooru", {"https://a/g.png", "https://a/q.jpg"},
                                      now);
            RemoteMedia::prune(db, now + RemoteMedia::kRetentionMs + 60'000);
            QSqlQuery q(db);
            q.exec("select ref from remote_media");
            while (q.next())
                left << q.value(0).toString();
            item = RemoteMedia::purged(db, "item").value("gelbooru");
        });
        QCOMPARE(left.size(), 3);
        QVERIFY(left.contains(used));
        QVERIFY(!left.contains(unused));
        QCOMPARE(item.fileUrl, QString("https://a/f.png"));
        QCOMPARE(item.previewUrl, QString("https://a/p.jpg"));
    }
    void legacyRefsAndPruning()
    {
        TestBackend tb;
        // Checkpoints written before opaque refs carried the URL itself.
        const QUrl url("https://img3.gelbooru.com/images/aa/bb/old.png");
        const QString legacy = QStringLiteral("r:") +
                               QString::fromLatin1(url.toEncoded().toBase64(
                                   QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        QCOMPARE(tb.backend->remoteMedia().url(legacy), url);
        QVERIFY(!tb.backend->remoteMedia().url("r:bm90IGEgdXJs").isValid()); // "not a url"

        const QString ref = tb.backend->remoteMedia().remember(QUrl("https://img3.gelbooru.com/x.png"));
        int rows = -1;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            RemoteMedia::prune(db, QDateTime::currentMSecsSinceEpoch() + RemoteMedia::kRetentionMs + 1);
            QSqlQuery q(db);
            q.exec("select count(*) from remote_media");
            q.next();
            rows = q.value(0).toInt();
        });
        QCOMPARE(rows, 0);
        Q_UNUSED(ref);
    }
    // G124: a workspace that is there but whose last access cannot be stored (the disk is full)
    // is not "not found": the picker would say that it no longer exists.
    void openOnAFullDiskDoesNotReadAsGone()
    {
        TestBackend tb;
        const QString id =
            tb.run(&WorkspaceService::create, "A", false).data.toObject()["id"].toString();
        QVERIFY(!id.isEmpty());
        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (!q.exec("create trigger disk_full before update of last_accessed_at on workspaces "
                        "begin select raise(fail, 'database or disk is full'); end"))
                qFatal("the trigger was not made");
        });
        const Result opened = tb.run(&WorkspaceService::open, id);
        QVERIFY2(opened.ok || opened.code != "NOT_FOUND", qPrintable(opened.message));
        QCOMPARE(tb.run(&WorkspaceService::open, "nope").code, QString("NOT_FOUND"));

        tb.backend->db().runBlocking([](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (!q.exec("create trigger full_rename before update of name on workspaces "
                        "begin select raise(fail, 'database or disk is full'); end") ||
                !q.exec("create trigger full_remove before delete on workspaces "
                        "begin select raise(fail, 'database or disk is full'); end"))
                qFatal("the triggers were not made");
        });
        QCOMPARE(tb.run(&WorkspaceService::rename, id, "B").code, QString("INTERNAL"));
        QCOMPARE(tb.run(&WorkspaceService::remove, id).code, QString("INTERNAL"));
        QCOMPARE(tb.run(&WorkspaceService::remove, "nope").code, QString("NOT_FOUND"));
    }
    void limit()
    {
        TestBackend tb;
        for (int i = 0; i < 20; ++i)
            QVERIFY(tb.run(&WorkspaceService::create, QString::number(i), false).ok);
        const Result r = tb.run(&WorkspaceService::create, "21", false);
        QCOMPARE(r.code, "WORKSPACE_LIMIT");
    }
};

QTEST_MAIN(WorkspaceServiceTest)
#include "tst_workspaceservice.moc"
