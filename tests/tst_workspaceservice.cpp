#include "backendtestutil.h"

#include <QJsonArray>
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
    void probesAnswerReady()
    {
        TestBackend tb;
        QVERIFY(tb.call("GET", "/api/auth/session").data.toObject()["authenticated"].toBool());
        QCOMPARE(tb.call("GET", "/api/ready").data.toObject()["database"].toString(), "ok");
        QVERIFY(tb.call("GET", "/health").ok);
    }
    void lifecycle()
    {
        TestBackend tb;
        QCOMPARE(tb.call("GET", "/api/workspaces").data.toObject()["workspaces"].toArray().size(), 0);
        QCOMPARE(tb.call("POST", "/api/workspaces", QJsonObject{{"name", "  "}}).status, 400);

        const Result made = tb.call("POST", "/api/workspaces", QJsonObject{{"name", "  My   space "}});
        QCOMPARE(made.status, 201);
        const QJsonObject ws = made.data.toObject();
        const QString id = ws["id"].toString();
        QCOMPARE(ws["name"].toString(), "My space");
        QCOMPARE(ws["checkpoint"].toObject()["version"].toInt(), 1);

        QCOMPARE(tb.call("PATCH", "/api/workspaces/" + id, QJsonObject{{"name", "Renamed"}}).status,
                 200);
        QCOMPARE(tb.call("GET", "/api/workspaces/" + id).data.toObject()["name"].toString(),
                 "Renamed");
        QCOMPARE(tb.call("GET", "/api/workspaces/nope").status, 404);
        QCOMPARE(tb.call("PATCH", "/api/workspaces/nope", QJsonObject{{"name", "x"}}).status, 404);

        // Lease routes are successful no-ops.
        QVERIFY(tb.call("POST", "/api/workspaces/" + id + "/heartbeat", QJsonObject{}).ok);
        QVERIFY(tb.call("POST", "/api/workspaces/" + id + "/release", QJsonObject{}).ok);
        const Result claimed = tb.call("POST", "/api/workspaces/" + id + "/claim",
                                       QJsonObject{{"instanceId", "x"}, {"takeover", false}});
        QVERIFY(claimed.ok);
        QCOMPARE(claimed.data.toObject()["id"].toString(), id);

        QVERIFY(tb.call("DELETE", "/api/workspaces/" + id).data.toObject()["deleted"].toBool());
        QCOMPARE(tb.call("DELETE", "/api/workspaces/" + id).status, 404);
    }
    void checkpointRoundTripAndOrdering()
    {
        TestBackend tb;
        const QString a = tb.call("POST", "/api/workspaces", QJsonObject{{"name", "A"}})
                              .data.toObject()["id"].toString();
        QTest::qWait(5);
        const QString b = tb.call("POST", "/api/workspaces", QJsonObject{{"name", "B"}})
                              .data.toObject()["id"].toString();
        auto order = [&] {
            QStringList names;
            const QJsonArray list =
                tb.call("GET", "/api/workspaces").data.toObject()["workspaces"].toArray();
            for (const QJsonValue &v : list)
                names << v.toObject()["name"].toString();
            return names;
        };
        QCOMPARE(order(), (QStringList{"B", "A"}));
        QTest::qWait(5);
        tb.call("POST", "/api/workspaces/" + a + "/claim", QJsonObject{});
        QCOMPARE(order(), (QStringList{"A", "B"}));

        Result put = tb.call("PUT", "/api/workspaces/" + b + "/checkpoint",
                             QJsonObject{{"updatedAt", 5000000000000.0},
                                         {"checkpoint", sampleCheckpoint()}});
        QVERIFY(put.ok);
        QVERIFY(put.data.toObject()["applied"].toBool());
        const QJsonObject got = tb.call("GET", "/api/workspaces/" + b).data.toObject();
        QCOMPARE(got["updatedAt"].toDouble(), 5000000000000.0);
        QCOMPARE(got["checkpoint"].toObject()["views"].toArray().size(), 1);
        QCOMPARE(got["checkpoint"].toObject()["activeId"].toString(), "v1");

        // An older write is not applied and reports the stored time.
        put = tb.call("PUT", "/api/workspaces/" + b + "/checkpoint",
                      QJsonObject{{"updatedAt", 1}, {"checkpoint", sampleCheckpoint()}});
        QVERIFY(!put.data.toObject()["applied"].toBool());
        QCOMPARE(put.data.toObject()["updatedAt"].toDouble(), 5000000000000.0);

        QCOMPARE(tb.call("PUT", "/api/workspaces/" + b + "/checkpoint",
                         QJsonObject{{"updatedAt", 9}, {"checkpoint", "nope"}})
                     .status,
                 400);
        QCOMPARE(tb.call("PUT", "/api/workspaces/zz/checkpoint",
                         QJsonObject{{"updatedAt", 9}, {"checkpoint", sampleCheckpoint()}})
                     .status,
                 404);
    }
    void limit()
    {
        TestBackend tb;
        for (int i = 0; i < 20; ++i)
            QVERIFY(tb.call("POST", "/api/workspaces", QJsonObject{{"name", QString::number(i)}}).ok);
        const Result r = tb.call("POST", "/api/workspaces", QJsonObject{{"name", "21"}});
        QCOMPARE(r.status, 409);
        QCOMPARE(r.code, "WORKSPACE_LIMIT");
    }
};

QTEST_MAIN(WorkspaceServiceTest)
#include "tst_workspaceservice.moc"
