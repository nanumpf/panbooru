#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "downloads.h"

#include <QtTest>

#include <QDir>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QTemporaryDir>

#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// Bug hunt F6: the Downloads singleton is made per engine (a dev QML reload makes a new engine);
// the one of a destroyed engine must go with it instead of staying wired to the downloader.
class TstDownloadsSingleton : public QObject
{
    Q_OBJECT

private slots:
    void singletonDiesWithItsEngine()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        panbooru::backend::DataPaths paths;
        paths.root = dir.filePath("data");
        paths.cache = dir.filePath("cache");
        QDir().mkpath(paths.root);
        panbooru::backend::Backend backend(paths);
        QString error;
        QVERIFY2(backend.open(&error), qPrintable(error));
        ApiBridge bridge(&backend);
        panbooru::app::AppContext context(&backend, &bridge);

        QPointer<Downloads> first;
        {
            QQmlEngine engine;
            panbooru::app::AppContext::attach(&engine, &context);
            first = engine.singletonInstance<Downloads *>("Panbooru", "Downloads");
            QVERIFY(first);
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(first.isNull(), "the first engine's Downloads model outlived its engine");
        QPointer<Downloads> second;
        {
            QQmlEngine engine; // the reload's engine
            panbooru::app::AppContext::attach(&engine, &context);
            second = engine.singletonInstance<Downloads *>("Panbooru", "Downloads");
            QVERIFY(second);
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY2(second.isNull(), "the reload's Downloads model outlived its engine");
    }
};

QTEST_MAIN(TstDownloadsSingleton)
#include "tst_downloadssingleton.moc"
