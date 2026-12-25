#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>

#include "backendaccess.h"
#include "backendtestutil.h"
#include "jobsfakes.h"
#include "svccall.h"
#include "importscontroller.h"
#include "backend/jobs/collectionimportstore.h"
#include "jobsmodel.h"
#include "settingscontroller.h"

class TstTaskControllers : public QObject
{
    Q_OBJECT

private slots:
    void settingsNeverExposeCredentials()
    {
        TestBackend t;
        SettingsController s(t.backend.get());
        QSignalSpy state(&s, &SettingsController::stateChanged);
        s.refresh();
        QTest::qWait(100);
        QVERIFY(!s.configured());

        QSignalSpy saved(&s, &SettingsController::saved);
        s.save("12345", "secret-key");
        QVERIFY(s.saving()); // until the keychain write finished
        QTRY_COMPARE(saved.count(), 1);
        QVERIFY(!s.saving());
        QVERIFY(s.configured());
        QVERIFY(!s.validated());
        // The stored values are not readable through any property.
        for (int i = 0; i < s.metaObject()->propertyCount(); ++i) {
            const QVariant v = s.metaObject()->property(i).read(&s);
            QVERIFY(!v.toString().contains("secret-key"));
            QVERIFY(!v.toString().contains("12345"));
        }

        QSignalSpy bad(&s, &SettingsController::saveFailed);
        s.save("", "");
        QTRY_COMPARE(bad.count(), 1);

        QSignalSpy cleared(&s, &SettingsController::cleared);
        s.clear();
        QVERIFY(s.saving());
        QTRY_COMPARE(cleared.count(), 1);
        QVERIFY(!s.saving());
        QVERIFY(!s.configured());
    }

    void favoriteImportNeedsCredentials()
    {
        TestBackend t;
        SettingsController s(t.backend.get());
        QSignalSpy failed(&s, &SettingsController::importFailed);
        s.importFavorites("123");
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(!s.importing());
    }

    void removalIdLoads()
    {
        TestBackend t;
        SettingsController s(t.backend.get());
        QSignalSpy loaded(&s, &SettingsController::removalIdLoaded);
        s.loadRemovalId();
        QTRY_COMPARE(loaded.count(), 1);
        QVERIFY(loaded.first().at(0).toBool());
        QCOMPARE(loaded.first().at(1).toString(), QString());
    }

    void importsFollowBackendChangesWithoutPolling()
    {
        TestBackend t;
        JobsModel jobs(t.backend.get());
        ImportsController imports(t.backend.get());
        imports.setSource(&jobs);
        QSignalSpy updated(&jobs, &JobsModel::tasksUpdated);
        jobs.setActive(true);
        QTRY_VERIFY(updated.count() >= 1);
        QCOMPARE(imports.rowCount(), 0);
        QCOMPARE(jobs.rowCount(), 0);

        const QJsonObject album =
            svc::createAlbum(svc::be(t), QJsonObject{{"name", "Target"}}).data.toObject();
        const QString albumId = album.value("id").toString();
        QVERIFY(!albumId.isEmpty());

        // Paused imports stay in the list, so the state is observable.
        QSignalSpy started(&imports, &ImportsController::started);
        QSignalSpy startFailed(&imports, &ImportsController::startFailed);
        imports.start({{"destination", "album"}, {"source", "favorites"}, {"query", ""}, {"albumId", albumId}});
        // Queued behind the create on the writer, before any claim. (Unpaused, this empty import could
        // finish between two reads of the list and never be seen.)
        imports.pauseAll();
        QTRY_VERIFY(started.count() + startFailed.count() == 1);
        QCOMPARE(startFailed.count(), 0);
        const QString id = started.first().at(0).toMap().value("id").toString();
        QVERIFY(!id.isEmpty());

        QTRY_COMPARE(imports.rowCount(), 1);
        QVERIFY(imports.finished().isEmpty());

        // A list refresh arrives from the backend signal alone: nothing here calls refresh().
        const int before = updated.count();
        emit t.backend->changed("imports");
        QTRY_VERIFY(updated.count() > before);

        QCOMPARE(imports.rowCount(), 1);
        QVERIFY(imports.finished().isEmpty());

        imports.start({{"destination", "bogus"}});
        QTRY_COMPARE(startFailed.count(), 1);
        QVERIFY(!startFailed.first().at(0).toString().isEmpty());

        jobs.setActive(false);
        QCOMPARE(jobs.rowCount(), 0);
        QVERIFY(jobs.tasks().isEmpty());
    }

    // Bug hunt F7: a safe-mode switch must re-read the task list, and an import that safe mode
    // now hides is not "finished".
    void safeModeSwitchRefreshesTasksAndHidesImportsWithoutFinishingThem()
    {
        TestBackend t;
        QVERIFY(!t.backend->safeMode());
        JobsModel jobs(t.backend.get());
        ImportsController imports(t.backend.get());
        imports.setSource(&jobs);
        QSignalSpy updated(&jobs, &JobsModel::tasksUpdated);
        jobs.setActive(true);
        QTRY_VERIFY(updated.count() >= 1);

        const QJsonObject album =
            svc::createAlbum(svc::be(t), QJsonObject{{"name", "Target"}}).data.toObject();
        const QString albumId = album.value("id").toString();
        QVERIFY(!albumId.isEmpty());

        QSignalSpy started(&imports, &ImportsController::started);
        imports.start({{"destination", "album"}, {"source", "favorites"}, {"query", ""}, {"albumId", albumId}});
        // Queued behind the create on the writer, before any claim: the import stays paused.
        imports.pauseAll();
        QTRY_COMPARE(started.count(), 1);
        emit t.backend->changed("imports");
        QTRY_COMPARE(imports.rowCount(), 1);
        QVERIFY(imports.finished().isEmpty());

        // The switch alone must refresh the bar (nothing else is signalled in the app).
        const int before = updated.count();
        t.backend->setSafeMode(true);
        const bool refreshedOnSwitch = QTest::qWaitFor([&] { return updated.count() > before; });

        // Any later jobs/imports change refreshes it: the hidden import must not count as finished.
        emit t.backend->changed("imports");
        QTRY_COMPARE(imports.rowCount(), 0);
        QTest::qWait(200);
        if (!imports.finished().isEmpty())
            qWarning("finished entry: %s",
                     qPrintable(imports.finished().first().toMap().value("title").toString()));
        QVERIFY2(imports.finished().isEmpty(), "an import hidden by safe mode was reported as finished");
        QVERIFY2(refreshedOnSwitch, "no task refresh after setSafeMode(true)");
    }

    void safeModeSwitchClearsFinishedImports()
    {
        TestBackend t;
        JobsModel jobs(t.backend.get());
        ImportsController imports(t.backend.get());
        imports.setSource(&jobs);
        jobs.setActive(true);
        emit jobs.tasksUpdated({{"finished", QVariantList{QVariantMap{{"id", "imp-1"}, {"title", "Add to Target"}}}}});
        QCOMPARE(imports.finished().size(), 1);

        t.backend->setSafeMode(true);
        QVERIFY2(imports.finished().isEmpty(), "a finished import from the other mode is still shown");
    }

    void jobsActionsReportUnknownIdsQuietly()
    {
        TestBackend t;
        JobsModel jobs(t.backend.get());
        jobs.setActive(true);
        QSignalSpy updated(&jobs, &JobsModel::tasksUpdated);
        jobs.cancel("nope");
        jobs.retry("nope");
        jobs.pauseAll();
        QTRY_VERIFY(jobs.paused());
        jobs.resumeAll();
        QTRY_VERIFY(!jobs.paused());
    }

    // G162: a failed import's card tells why it failed and names its own booru.
    void failedImportSaysWhy_data()
    {
        QTest::addColumn<QString>("booru");
        QTest::addColumn<QString>("says");
        QTest::newRow("switched off") << "safebooru.org" << "Safebooru is switched off";
        QTest::newRow("rejected key") << "rule34.xxx" << "Rule34.xxx rejected the request. Check the API key.";
    }
    void failedImportSaysWhy()
    {
        QFETCH(QString, booru);
        QFETCH(QString, says);
        const bool off = booru == "safebooru.org";
        jobstest::DataDir data;
        auto backend = data.open();
        waitForBoorus(*backend);
        for (const auto &profile : panbooru::core::knownBoorus())
            if (profile.id == booru) {
                const auto r = runOn(*backend, &panbooru::backend::BooruRegistry::add, profile, QByteArray());
                QVERIFY2(r.ok, qPrintable(r.message));
            }
        if (!off) {
            const auto keys = panbooru::backend::secretKeys(booru);
            backend->secrets().set(keys.userId, "42");
            backend->secrets().set(keys.apiKey, "a-revoked-key");
        }
        auto fetcher = std::make_unique<FakeFetcher>();
        FakeFetcher *fake = fetcher.get();
        fake->holdMedia = true;
        fake->handler = [off, booru](const QUrlQuery &q) -> std::optional<QByteArray> {
            if (!off)
                return QByteArray("\"Missing authentication.\"");
            return jobstest::booruPostsPage(booru, q.queryItemValue("pid").toInt(), 45);
        };
        fake->hold = off;
        backend->setFetcher(std::move(fetcher));

        JobsModel jobs(backend.get());
        jobs.setActive(true);
        const auto created = svc::createImport(
            *backend, QJsonObject{{"destination", "favorite"}, {"source", "gelbooru"},
                                  {"query", "cat"}, {"booru", booru}});
        QVERIFY2(created.ok, qPrintable(created.message));
        if (off) {
            QTRY_COMPARE_WITH_TIMEOUT(fake->pending.size(), 1, 10000);
            QVERIFY(runOn(*backend, &panbooru::backend::BooruRegistry::setEnabled, booru, false).ok);
            fake->flush();
        }
        const auto card = [&] {
            const QVariantList imports = jobs.tasks().value("imports").toList();
            return imports.isEmpty() ? QVariantMap() : imports.first().toMap();
        };
        QTRY_COMPARE_WITH_TIMEOUT(card().value("state").toString(), QString("failed"), 10000);
        const QString failure = card().value("failure").toString();
        QVERIFY2(failure.contains(says, Qt::CaseInsensitive), qPrintable(failure));
        QVERIFY2(!failure.contains("Gelbooru"), qPrintable(failure));
    }

    // G164: the posts of a failed-downloads card are marked like every other place that draws a
    // saved post, so that a blacklisted one can be drawn blurred (docs/features/tag-blacklist.md,
    // "Albums and Favorites: blur").
    void failedOriginalsMarkBlacklistedPosts()
    {
        jobstest::DataDir data;
        auto backend = data.open();
        backend->setFetcher(std::make_unique<FakeFetcher>()); // every download answers 404
        backend->setBlacklist("ws", {{"gore"}, {}});
        const auto favorite = [&](const QString &id, const QString &tag) {
            return svc::addFavorite(*backend,
                                    QJsonObject{{"remoteId", id}, {"tags", QJsonArray{tag}},
                                                {"width", 10}, {"height", 10}, {"rating", "general"},
                                                {"fileUrl", "https://img3.gelbooru.com/images/ab/cd/" + id + ".jpg"}})
                .ok;
        };
        QVERIFY(favorite("1", "gore"));
        QVERIFY(favorite("2", "solo"));
        JobsModel jobs(backend.get());
        jobs.setActive(true);
        const auto posts = [&] {
            QHash<QString, QVariantMap> out;
            for (const QVariant &group : jobs.tasks().value("failedGroups").toList())
                for (const QVariant &post : group.toMap().value("posts").toList())
                    out.insert(post.toMap().value("postId").toString(), post.toMap());
            return out;
        };
        QTRY_COMPARE_WITH_TIMEOUT(posts().size(), 2, 10000);
        QVERIFY(!posts().value("2").value("blacklisted").toBool());
        QVERIFY(posts().value("1").value("blacklisted").toBool());
        // The marks follow the blacklist.
        backend->setBlacklist("ws", {{"solo"}, {}});
        QTRY_VERIFY(posts().value("2").value("blacklisted").toBool());
        QVERIFY(!posts().value("1").value("blacklisted").toBool());
    }

    // G164: every post a card shows is marked: the first ones of each message, not of all failed
    // downloads. In a safe workspace those are the first ones it does not hide.
    void everyShownFailedOriginalIsMarked_data()
    {
        QTest::addColumn<bool>("safe");
        QTest::newRow("all posts") << false;
        QTest::newRow("safe workspace") << true;
    }
    void everyShownFailedOriginalIsMarked()
    {
        QFETCH(bool, safe);
        jobstest::DataDir data;
        auto backend = data.open();
        backend->setFetcher(std::make_unique<FakeFetcher>()); // every download answers 404
        for (int id = 1; id <= 24; ++id) {
            const QString url = QString("https://img3.gelbooru.com/images/ab/cd/%1.jpg").arg(id);
            const QJsonObject post{{"remoteId", QString::number(id)}, {"tags", QJsonArray{"gore"}},
                                   {"width", 10}, {"height", 10},
                                   {"rating", id <= 8 ? "explicit" : "general"}, {"fileUrl", url}};
            QVERIFY(svc::addFavorite(*backend, post).ok);
        }
        QTRY_COMPARE_WITH_TIMEOUT(
            jobstest::scalar(*backend, "select count(*) from jobs where state = 'failed'").toInt(), 24, 10000);
        // The last ones failed for another reason, which has a card of its own.
        jobstest::exec(*backend, "update jobs set error = case when item_id in (select id from saved_items "
                                 "where cast(remote_id as integer) > 16) then 'verification failed' "
                                 "else 'unavailable' end");
        backend->setBlacklist("ws", {{"gore"}, {}});
        backend->setSafeMode(safe);
        JobsModel jobs(backend.get());
        jobs.setActive(true);
        QTRY_COMPARE(jobs.tasks().value("failedGroups").toList().size(), 2);
        QStringList ids;
        for (const QVariant &group : jobs.tasks().value("failedGroups").toList())
            for (const QVariant &v : group.toMap().value("posts").toList()) {
                const QVariantMap post = v.toMap();
                ids << post.value("postId").toString();
                QVERIFY2(post.value("blacklisted").toBool(), qPrintable(ids.last()));
            }
        const QString first = safe ? "9 10 11 12 13 14" : "1 2 3 4 5 6";
        QCOMPARE(ids.join(' '), first + " 17 18 19 20 21 22");
    }

    // G162: the card shows what the import service wrote for the owner, never other text.
    void onlyOwnMessagesReachTheImportCard()
    {
        using panbooru::backend::jobs::ownerMessage;
        for (const char *own : {"Safebooru is switched off", "safebooru.org was removed",
                                "Rule34.xxx needs its user id and API key",
                                "TBIB can't run this search", "TBIB rejected the request",
                                "Rule34.xxx rejected the request. Check the API key."})
            QCOMPARE(ownerMessage(own), QString(own));
        for (const char *other : {"", "source auth required", "source unavailable", "boom",
                                  "https://x.test/index.php?api_key=K was removed",
                                  "Safebooru is switched off\n<html>",
                                  "Safebooru was removed: api_key=K"})
            QCOMPARE(ownerMessage(other), QString());
    }
};

QTEST_MAIN(TstTaskControllers)
#include "tst_taskcontrollers.moc"
