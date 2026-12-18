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

    static QVariantMap job(const QString &id, const QString &state, const QString &error = {},
                           const QString &postId = {}, double progress = 0)
    {
        return {{"id", id},
                {"state", state},
                {"progress", progress},
                {"error", error.isEmpty() ? QVariant() : QVariant(error)},
                {"itemId", "item-" + id},
                {"postId", postId.isEmpty() ? QVariant() : QVariant(postId)}};
    }
    static QVariantMap jobsSnapshot(const QVariantList &jobs, const QVariant &transfer = {},
                                    const QVariantList &imports = {})
    {
        return {{"jobs", jobs},
                {"transfer", transfer},
                {"paused", false},
                {"imports", imports},
                {"searchDownloads", QVariantList()}};
    }
    static QVariantMap import(const QString &id, const QString &state, QVariant total = 100,
                              int added = 0)
    {
        return {{"id", id},          {"state", state},
                {"operation", "add"}, {"source", "query"},
                {"destinationName", "Cats"}, {"destinationKind", "album"},
                {"albumId", "album-1"}, {"addedCount", added},
                {"examined", QVariant()}, {"total", total},
                {"stage", QVariant()}, {"error", QVariant()}};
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

    // Bug hunt F8: a safe workspace's snapshot hides non-safe rows (listDownloads(db, safe=true));
    // coming back must not announce an already-announced done download again.
    void doneDownloadNotAnnouncedAgainAfterSafeRoundTrip()
    {
        TaskLogic logic;
        logic.update(snapshot({download("a", "running", 1, 0, 3)}));
        QVariantMap r = logic.update(snapshot({download("a", "done", 3, 0, 3)}));
        QCOMPARE(r.value("finishedDownloads").toList().size(), 1); // announced once
        logic.update(snapshot(QVariantList())); // safe workspace: row hidden
        r = logic.update(snapshot({download("a", "done", 3, 0, 3)})); // back in a non-safe one
        QVERIFY2(r.value("finishedDownloads").toList().isEmpty(),
                 "done download announced again after a safe-workspace round trip");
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
        QVERIFY(!dl.contains("rate"));
        QCOMPARE(r.value("percent").toInt(), 70);
    }

    // Failed originals: one group per reason, in order of first appearance, naming their posts.
    void failedOriginalsGroupByReason()
    {
        QVariantList jobs;
        for (int i = 0; i < 8; ++i)
            jobs << job(QStringLiteral("u%1").arg(i), "failed", "unavailable", QString::number(100 + i));
        jobs.insert(1, job("v", "failed", "verification failed", "555"));
        jobs << job("local", "failed", "verification failed"); // not from Gelbooru: no post id
        // Errors the owner cannot tell apart share one group.
        jobs << job("t", "failed", "timeout") << job("h", "failed", "http 503");
        TaskLogic logic;
        const QVariantMap r = logic.update(jobsSnapshot(jobs));
        const QVariantList groups = r.value("failedGroups").toList();
        QCOMPARE(groups.size(), 3);
        QCOMPARE(groups.at(2).toMap().value("message").toString(), QStringLiteral("The download failed."));
        QCOMPARE(groups.at(2).toMap().value("ids").toList(), QVariantList({"t", "h"}));

        const QVariantMap unavailable = groups.at(0).toMap();
        QCOMPARE(unavailable.value("message").toString(), QStringLiteral("This file is unavailable."));
        QCOMPARE(unavailable.value("count").toInt(), 8);
        QCOMPARE(unavailable.value("title").toString(), QStringLiteral("8 originals"));
        QCOMPARE(unavailable.value("ids").toList().size(), 8);
        QCOMPARE(unavailable.value("posts").toList().size(), 6);
        QCOMPARE(unavailable.value("extra").toInt(), 2);
        const QVariantMap first = unavailable.value("posts").toList().first().toMap();
        QCOMPARE(first.value("postId").toString(), QStringLiteral("100"));
        QCOMPARE(first.value("itemId").toString(), QStringLiteral("item-u0"));

        const QVariantMap verify = groups.at(1).toMap();
        QCOMPARE(verify.value("count").toInt(), 2);
        QCOMPARE(verify.value("ids").toList(), QVariantList({"v", "local"}));
        QCOMPARE(verify.value("posts").toList().at(1).toMap().value("postId").toString(), QString());

        QCOMPARE(r.value("failedJobIds").toList().size(), 12);
        QCOMPARE(r.value("caption").toString(), QStringLiteral("12 tasks failed"));
        QCOMPARE(r.value("summary").toString(), QStringLiteral("12 failed"));
    }

    void oneFailedOriginalNamesItsPost()
    {
        TaskLogic logic;
        QVariantMap r = logic.update(jobsSnapshot({job("a", "failed", "unavailable", "4242")}));
        const QVariantMap g = r.value("failedGroups").toList().first().toMap();
        QCOMPARE(g.value("title").toString(), QStringLiteral("Original of post 4242"));
        QCOMPARE(r.value("caption").toString(), QStringLiteral("An original failed"));

        r = logic.update(jobsSnapshot({job("b", "failed", "unavailable")}));
        QCOMPARE(r.value("failedGroups").toList().first().toMap().value("title").toString(),
                 QStringLiteral("1 original"));
    }

    // The bar says what the card says.
    void originalsCaptionMatchesCard()
    {
        TaskLogic logic;
        const QVariantMap transfer{{"loaded", 12e6}, {"total", 48e6}, {"bytesPerSecond", 1e6}, {"filesDone", 0}};
        QVariantMap r = logic.update(jobsSnapshot({job("a", "leased", {}, {}, 0.25)}, transfer));
        QCOMPARE(r.value("caption").toString(), QStringLiteral("Downloading 1 original"));
        QCOMPARE(r.value("captionEnd").toString(), QStringLiteral("25%"));
        const QVariantMap dl = r.value("downloads").toMap();
        QCOMPARE(dl.value("title").toString(), QStringLiteral("Downloading 1 original"));
        QCOMPARE(dl.value("bytes").toString(), QStringLiteral("12.0 MB of 48.0 MB"));
        QCOMPARE(r.value("summary").toString(), QStringLiteral("1 running"));

        r = logic.update(jobsSnapshot({job("a", "leased", {}, {}, 0.5), job("b", "queued")}, transfer));
        QCOMPARE(r.value("caption").toString(), QStringLiteral("Downloading 2 originals"));
        QCOMPARE(r.value("downloads").toMap().value("bytes").toString(), QString());
    }

    void importCaptionMatchesCard()
    {
        TaskLogic logic;
        QVariantMap r = logic.update(jobsSnapshot({}, {}, {import("i", "leased", 200, 30)}));
        const QVariantMap card = r.value("imports").toList().first().toMap();
        QCOMPARE(card.value("stateText").toString(), QStringLiteral("15%"));
        QCOMPARE(r.value("caption").toString(), QStringLiteral("Add to Cats"));
        QCOMPARE(r.value("captionEnd").toString(), QStringLiteral("15%"));
        QVERIFY(r.value("captionEndIsProgress").toBool());
        QCOMPARE(card.value("albumId").toString(), QStringLiteral("album-1"));
        QCOMPARE(card.value("destinationKind").toString(), QStringLiteral("album"));

        // No total yet: the card says "Running" and the bar leaves it to the meter.
        r = logic.update(jobsSnapshot({}, {}, {import("i", "leased", QVariant(), 30)}));
        QCOMPARE(r.value("imports").toList().first().toMap().value("stateText").toString(),
                 QStringLiteral("Running"));
        QCOMPARE(r.value("captionEnd").toString(), QString());

        r = logic.update(jobsSnapshot({}, {}, {import("i", "paused", 200, 30)}));
        QCOMPARE(r.value("captionEnd").toString(), QStringLiteral("Paused"));
        QVERIFY(!r.value("captionEndIsProgress").toBool());
    }

    void summaryCountsEachState()
    {
        TaskLogic logic;
        QVariantMap data = jobsSnapshot({job("f", "failed", "unavailable")}, {},
                                        {import("a", "leased"), import("b", "queued"), import("c", "paused")});
        data.insert("searchDownloads", QVariantList{download("d", "running", 1, 0, 4)});
        const QVariantMap r = logic.update(data);
        QCOMPARE(r.value("summary").toString(), QStringLiteral("2 running, 1 queued, 1 paused, 1 failed"));
        QCOMPARE(logic.update(snapshot({})).value("summary").toString(), QStringLiteral("Background tasks"));
    }

    // The safe-mode tag check (TagSafety's warm-up) is a task like the others: a card, the bar's
    // caption and meter, the summary; it has no actions.
    void tagCheckIsATask()
    {
        TaskLogic logic;
        QVariantMap data = snapshot({});
        data.insert("tagCheck", QVariantMap{{"checked", 4300}, {"total", 20000}});
        QVariantMap r = logic.update(data);
        QVERIFY(r.value("active").toBool());
        QCOMPARE(r.value("caption").toString(), QStringLiteral("Checking tags for safe mode"));
        QCOMPARE(r.value("captionEnd").toString(), QStringLiteral("22%"));
        QVERIFY(r.value("captionEndIsProgress").toBool());
        QCOMPARE(r.value("percent").toInt(), 22);
        QCOMPARE(r.value("summary").toString(), QStringLiteral("1 running"));
        QVERIFY(!r.value("pausable").toBool());
        const QVariantMap card = r.value("tagCheck").toMap();
        QCOMPARE(card.value("title").toString(), QStringLiteral("Checking tags for safe mode"));
        QCOMPARE(card.value("stateText").toString(), QStringLiteral("22%"));
        QCOMPARE(card.value("percent").toInt(), 22);
        QCOMPARE(card.value("detail").toString(), QStringLiteral("4,300 of 20,000 tags"));

        data.insert("searchDownloads", QVariantList{download("a", "running", 1, 0, 4)});
        r = logic.update(data);
        QCOMPARE(r.value("caption").toString(), QStringLiteral("2 tasks"));
        QCOMPARE(r.value("captionEnd").toString(), QStringLiteral("24%")); // (25 + 22) / 2
        QCOMPARE(r.value("summary").toString(), QStringLiteral("2 running"));

        // Gone after running: it finished.
        r = logic.update(snapshot({download("a", "running", 1, 0, 4)}));
        QVERIFY(r.value("completed").toBool());
        QVERIFY(r.value("tagCheck").toMap().isEmpty());
    }

    void tagCheckAbsentIsNotATask()
    {
        TaskLogic logic;
        QVariantMap data = snapshot({});
        data.insert("tagCheck", QVariant());
        const QVariantMap r = logic.update(data);
        QVERIFY(!r.value("active").toBool());
        QVERIFY(!r.value("completed").toBool());
        QCOMPARE(r.value("caption").toString(), QStringLiteral("Background tasks"));
    }

    void downloadStateText()
    {
        TaskLogic logic;
        QCOMPARE(only(logic.update(snapshot({download("a", "running", 1, 0, 4)}))).value("stateText").toString(),
                 QStringLiteral("25%"));
        QCOMPARE(only(logic.update(snapshot({download("a", "queued")}))).value("stateText").toString(),
                 QStringLiteral("Queued"));
        QCOMPARE(only(logic.update(snapshot({download("a", "done", 4, 0, 4)}))).value("stateText").toString(),
                 QStringLiteral("Completed"));
    }
};

QTEST_MAIN(TstTaskLogic)
#include "tst_tasklogic.moc"
