// Prefs keys that other parts of the app rely on.

#include "motion.h"
#include "prefs.h"
#include "reducedmotion.h"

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

    void searchPins()
    {
        Prefs prefs;
        QCOMPARE(prefs.searchPins(), QStringList({"rating", "order"}));
        QSignalSpy spy(&prefs, &Prefs::searchPinsChanged);
        QSignalSpy changed(&prefs, &Prefs::changed);
        prefs.setSearchPins({"blacklist", "nonsense", "media", "media"});
        QCOMPARE(prefs.searchPins(), QStringList({"media", "blacklist"}));
        prefs.setSearchPins({"blacklist", "media"});
        QCOMPARE(spy.count(), 1);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().toString(), QString("panbooru-search-pins"));
        QCOMPARE(QSettings().value("panbooru-search-pins").toStringList(),
                 QStringList({"media", "blacklist"}));
        prefs.setSearchPins({});
        QCOMPARE(prefs.searchPins(), QStringList()); // empty is a choice, not "use the default"
    }

    void searchPinsSurviveBadStoredValues()
    {
        Prefs prefs;
        QSettings().setValue("panbooru-search-pins", QStringLiteral("order"));
        QCOMPARE(prefs.searchPins(), QStringList({"order"}));
        QSettings().setValue("panbooru-search-pins", 42);
        QCOMPARE(prefs.searchPins(), QStringList());
        QSettings().setValue("panbooru-search-pins",
                             QStringList({"order", "bogus", "rating", "order"}));
        QCOMPARE(prefs.searchPins(), QStringList({"rating", "order"}));
        QSettings().remove("panbooru-search-pins");
        QCOMPARE(prefs.searchPins(), QStringList({"rating", "order"}));
    }

    void slideshow()
    {
        Prefs prefs;
        QCOMPARE(prefs.slideshowInterval(), 5);
        QCOMPARE(prefs.slideshowVideosToEnd(), true);
        QCOMPARE(prefs.slideshowLongestVideo(), 120);
        QSignalSpy spy(&prefs, &Prefs::slideshowChanged);
        prefs.setSlideshowInterval(0);
        QCOMPARE(prefs.slideshowInterval(), 1);
        prefs.setSlideshowInterval(5000);
        QCOMPARE(prefs.slideshowInterval(), 600);
        prefs.setSlideshowVideosToEnd(false);
        QCOMPARE(prefs.slideshowVideosToEnd(), false);
        prefs.setSlideshowLongestVideo(30);
        QCOMPARE(prefs.slideshowLongestVideo(), 30);
        QCOMPARE(spy.count(), 4);
        prefs.setSlideshowLongestVideo(30);
        QCOMPARE(spy.count(), 4);
        // The number fields in Settings write by key.
        prefs.set("slideshow/interval", "10");
        QCOMPARE(prefs.slideshowInterval(), 10);
        QCOMPARE(spy.count(), 5);
    }

    void motionOffWhenReduced()
    {
        Motion motion;
        QSignalSpy spy(&motion, &Motion::reducedChanged);
        motion.setForceReduced(true);
        motion.setForceReduced(true);
        QVERIFY(motion.reduced());
        QCOMPARE(motion.ms(260), 0);
        motion.setForceReduced(false);
        const bool system = panbooru::app::systemReducedMotion();
        QCOMPARE(motion.ms(260), system ? 0 : 260);
        QCOMPARE(spy.count(), system ? 0 : 2);
    }
};

QTEST_GUILESS_MAIN(TstPrefs)
#include "tst_prefs.moc"
