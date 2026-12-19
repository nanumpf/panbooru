// Prefs keys that other parts of the app rely on.

#include "prefs.h"

#include <QSettings>
#include <QStandardPaths>
#include <QtTest>

class TstPrefs : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("panbooru-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_prefs"));
        QSettings().clear();
    }
    void cleanupTestCase() { QSettings().clear(); }

    void blacklistCollectionsMode()
    {
        Prefs prefs;
        QCOMPARE(prefs.blacklistCollectionsMode(), QString("blur"));
        QSignalSpy spy(&prefs, &Prefs::blacklistCollectionsModeChanged);
        prefs.setBlacklistCollectionsMode("hide");
        QCOMPARE(prefs.blacklistCollectionsMode(), QString("hide"));
        QCOMPARE(QSettings().value("blacklist/collectionsMode").toString(), QString("hide"));
        prefs.setBlacklistCollectionsMode("bogus");
        QCOMPARE(prefs.blacklistCollectionsMode(), QString("hide"));
        prefs.setBlacklistCollectionsMode("show");
        QCOMPARE(spy.count(), 2);
        prefs.set("blacklist/collectionsMode", "nonsense");
        QCOMPARE(prefs.blacklistCollectionsMode(), QString("blur"));
    }

    // The sidebar's album section starts unfolded; folding is remembered and signalled once.
    void albumsFolded()
    {
        Prefs prefs;
        QVERIFY(!prefs.albumsFolded());
        QSignalSpy spy(&prefs, &Prefs::albumsFoldedChanged);
        prefs.setAlbumsFolded(true);
        prefs.setAlbumsFolded(true);
        QVERIFY(Prefs().albumsFolded());
        QCOMPARE(spy.count(), 1);
        prefs.setAlbumsFolded(false);
        QVERIFY(!prefs.albumsFolded());
    }

    void developerMode()
    {
        Prefs prefs;
        QVERIFY(!prefs.developerMode());
        QSignalSpy spy(&prefs, &Prefs::developerModeChanged);
        prefs.setDeveloperMode(true);
        prefs.setDeveloperMode(true);
        QVERIFY(Prefs().developerMode());
        QCOMPARE(spy.count(), 1);
        prefs.setDeveloperMode(false);
        QVERIFY(!prefs.developerMode());
    }
};

QTEST_GUILESS_MAIN(TstPrefs)
#include "tst_prefs.moc"
