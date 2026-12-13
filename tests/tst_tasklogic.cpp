#include "tasklogic.h"

#include <QtTest>

// TaskLogic::update: the search download cards next to imports and original downloads.
class TstTaskLogic : public QObject
{
    Q_OBJECT

    static QVariantMap download(const QString &id, const QString &state, int written = 0,
                                int skipped = 0, QVariant total = QVariant())
    {
        QVariantMap v{{"id", id},
                      {"name", "blue_sky"},
                      {"folderName", "blue_sky"},
                      {"state", state},
                      {"phase", "walk"},
                      {"error", state == "failed" ? "Disk full" : ""},
                      {"written", written},
                      {"skipped", skipped},
                      {"bytes", 2048 * written}};
        if (total.isValid())
            v.insert("total", total);
        return v;
    }
    static QVariantMap snapshot(const QVariantList &downloads, const QVariantList &imports = {})
    {
        return {{"jobs", QVariantList()},
                {"transfer", QVariant()},
                {"paused", false},
                {"imports", imports},
                {"searchDownloads", downloads}};
    }
    static QStringList actions(const QVariantMap &view)
    {
        QStringList out;
        for (const QVariant &a : view.value("actions").toList())
            out << a.toString();
        return out;
    }
    static QVariantMap only(const QVariantMap &result)
    {
        const QVariantList list = result.value("searchDownloads").toList();
        return list.size() == 1 ? list.first().toMap() : QVariantMap();
    }

private slots:
    void downloadCardStates()
    {
        TaskLogic logic;
        QVariantMap v = only(logic.update(snapshot({download("a", "running", 140, 0, 1204)})));
        QCOMPARE(v.value("title").toString(), QStringLiteral("Download “blue_sky”"));
        QCOMPARE(v.value("tone").toString(), QStringLiteral("running"));
        QCOMPARE(actions(v), QStringList({"pause", "cancel"}));
        QCOMPARE(v.value("percent").toInt(), 12);
        QCOMPARE(v.value("detail").toString(), QStringLiteral("140 of 1,204"));
        QCOMPARE(v.value("detailEnd").toString(), QStringLiteral("287 KB"));

        v = only(logic.update(snapshot({download("a", "queued")})));
        QCOMPARE(v.value("tone").toString(), QStringLiteral("running"));
        QCOMPARE(v.value("percent").toInt(), -1);
        QCOMPARE(actions(v), QStringList({"pause", "cancel"}));

        v = only(logic.update(snapshot({download("a", "paused", 3, 0, 10)})));
        QCOMPARE(v.value("tone").toString(), QStringLiteral("paused"));
        QCOMPARE(actions(v), QStringList({"resume", "cancel"}));

        v = only(logic.update(snapshot({download("a", "failed", 3, 0, 10)})));
        QCOMPARE(v.value("tone").toString(), QStringLiteral("failed"));
        QCOMPARE(v.value("failure").toString(), QStringLiteral("Disk full"));
        QCOMPARE(actions(v), QStringList({"retry", "dismiss"}));

        v = only(logic.update(snapshot({download("a", "done", 9, 1, 10)})));
        QCOMPARE(v.value("tone").toString(), QStringLiteral("done"));
        QCOMPARE(v.value("percent").toInt(), 100);
        QCOMPARE(v.value("skipped").toInt(), 1);
        QCOMPARE(actions(v), QStringList({"show", "retry-skipped", "dismiss"}));

        v = only(logic.update(snapshot({download("a", "done", 10, 0, 10)})));
        QCOMPARE(actions(v), QStringList({"show", "dismiss"}));
    }

    void downloadFinishedOnce()
    {
        TaskLogic logic;
        QVariantMap r = logic.update(snapshot({download("a", "running", 1, 0, 3)}));
        QVERIFY(r.value("finishedDownloads").toList().isEmpty());
        QVERIFY(r.value("active").toBool());
        r = logic.update(snapshot({download("a", "done", 3, 0, 3)}));
        const QVariantList finished = r.value("finishedDownloads").toList();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().toMap().value("id").toString(), QStringLiteral("a"));
        QCOMPARE(finished.first().toMap().value("name").toString(), QStringLiteral("blue_sky"));
        QCOMPARE(finished.first().toMap().value("written").toInt(), 3);
        QVERIFY(r.value("completed").toBool());
        QVERIFY(!r.value("active").toBool());
        r = logic.update(snapshot({download("a", "done", 3, 0, 3)}));
        QVERIFY(r.value("finishedDownloads").toList().isEmpty());
    }

    void doneRowsSeenFirstAreNotFinished()
    {
        TaskLogic logic;
        const QVariantMap r = logic.update(snapshot({download("a", "done", 3, 0, 3)}));
        QVERIFY(r.value("finishedDownloads").toList().isEmpty());
        QVERIFY(!r.value("empty").toBool());
    }

    void downloadCaption()
    {
        TaskLogic logic;
        QVariantMap r = logic.update(snapshot({download("a", "running", 1, 0, 4)}));
        QCOMPARE(r.value("caption").toString(), QStringLiteral("Download “blue_sky”"));
        QCOMPARE(r.value("captionEnd").toString(), QStringLiteral("25%"));
        QVERIFY(r.value("pausable").toBool());

        r = logic.update(snapshot({download("a", "running", 1, 0, 4), download("b", "queued")}));
        QCOMPARE(r.value("caption").toString(), QStringLiteral("2 tasks"));

        r = logic.update(snapshot({download("a", "paused", 1, 0, 4)}));
        QCOMPARE(r.value("captionEnd").toString(), QStringLiteral("Paused"));
        QVERIFY(!r.value("pausable").toBool());
        QVERIFY(r.value("resumable").toBool());
    }

    void failedDownloadCounts()
    {
        TaskLogic logic;
        const QVariantMap r = logic.update(snapshot({download("a", "failed", 1, 0, 4)}));
        QCOMPARE(r.value("failureCount").toInt(), 1);
        QVERIFY(r.value("failed").toBool());
        QCOMPARE(r.value("caption").toString(), QStringLiteral("Download “blue_sky” failed"));
    }

    // Original downloads count files, not bytes: one big file left does not hold the bar back.
    void originalsCountFiles()
    {
        const QVariantList jobs{
            QVariantMap{{"id", "j1"}, {"state", "leased"}, {"progress", 0.5}},
            QVariantMap{{"id", "j2"}, {"state", "queued"}, {"progress", 0}},
        };
        // 3 files done (2 MB), the leased one half of 98 MB: bytes say 51%, files say 70%.
        const QVariantMap data{
            {"jobs", jobs},
            {"transfer", QVariantMap{{"loaded", 51e6},
                                     {"total", 100e6},
                                     {"bytesPerSecond", 1e6},
                                     {"filesDone", 3}}},
            {"paused", false},
            {"imports", QVariantList()},
            {"searchDownloads", QVariantList()}};
        TaskLogic logic;
        const QVariantMap r = logic.update(data);
        const QVariantMap dl = r.value("downloads").toMap();
        QCOMPARE(dl.value("percent").toInt(), 70);
        QCOMPARE(dl.value("sizes").toString(), QStringLiteral("3 of 5"));
        QCOMPARE(dl.value("rate").toString(), QStringLiteral("1.00 MB/s"));
        QCOMPARE(r.value("percent").toInt(), 70);
    }
};

QTEST_MAIN(TstTaskLogic)
#include "tst_tasklogic.moc"
