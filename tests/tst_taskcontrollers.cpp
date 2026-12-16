#include <QJsonObject>
#include <QSignalSpy>
#include <QtTest>

#include "backendaccess.h"
#include "backendtestutil.h"
#include "svccall.h"
#include "importscontroller.h"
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
        QTRY_VERIFY(started.count() + startFailed.count() == 1);
        QCOMPARE(startFailed.count(), 0);
        const QString id = started.first().at(0).toMap().value("id").toString();
        QVERIFY(!id.isEmpty());

        // A list refresh arrives from the backend signal alone: nothing here calls refresh().
        const int before = updated.count();
        emit t.backend->changed("imports");
        QTRY_VERIFY(updated.count() > before);

        // The import either finished (and was reported once) or is still listed.
        QTRY_VERIFY(imports.rowCount() == 1 || !imports.finished().isEmpty() ||
                    jobs.tasks().value("completed").toBool());

        imports.start({{"destination", "bogus"}});
        QTRY_COMPARE(startFailed.count(), 1);
        QVERIFY(!startFailed.first().at(0).toString().isEmpty());

        jobs.setActive(false);
        QCOMPARE(jobs.rowCount(), 0);
        QVERIFY(jobs.tasks().isEmpty());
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
};

QTEST_MAIN(TstTaskControllers)
#include "tst_taskcontrollers.moc"
