#include "apibridge.h"
#include "mediaimageprovider.h"

#include "backend/backend.h"
#include "backendaccess.h"
#include "backend/log.h"

#include <QDir>
#include <QGuiApplication>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>

int main(int argc, char *argv[])
{
    panbooru::backend::installRedactingMessageHandler();

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName("Panbooru");
    QGuiApplication::setOrganizationName("Panbooru");
    QGuiApplication::setOrganizationDomain("panbooru.local");

    // The UI is fully custom-themed on top of the Basic style (see docs/PORT-PLAN.md, D5).
    QQuickStyle::setStyle("Basic");

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);
    panbooru::backend::DataPaths paths;
    paths.root = qEnvironmentVariableIsSet("PANBOORU_DATA_DIR")
                     ? qEnvironmentVariable("PANBOORU_DATA_DIR")
                     : dataDir;
    paths.cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);

    // One process owns the library (there are no workspace leases any more). The lock goes
    // before the database is opened.
    QDir().mkpath(paths.root);
    QLockFile instanceLock(paths.root + "/panbooru.lock");
    if (!instanceLock.tryLock(0)) {
        const QString message = QStringLiteral(
            "Panbooru is already running with this library. Close the other window first.");
        qCritical().noquote() << message;
        QQmlApplicationEngine notice;
        notice.loadData(QByteArrayLiteral(
            "import Qt.labs.platform\n"
            "MessageDialog { visible: true; text: \"Panbooru is already running\"\n"
            "  informativeText: \"Another Panbooru is using this library. Close it first.\"\n"
            "  buttons: MessageDialog.Ok; onAccepted: Qt.quit(); onRejected: Qt.quit() }"));
        if (!notice.rootObjects().isEmpty())
            app.exec(); // until the dialog is dismissed
        return 1;
    }

    panbooru::backend::Backend backend(paths);
    panbooru::app::setAppBackend(&backend);
    QString backendError;
    if (!backend.open(&backendError)) {
        qCritical().noquote() << "Cannot open library:" << backendError;
        return 1;
    }

    // Safe mode fails closed until a workspace is claimed; claim/create set the workspace's real
    // value (docs/SAFE-MODE-PLAN.md §3).
    backend.setSafeMode(true);

    ApiBridge bridge(&backend);
    ApiBridge::setInstance(&bridge);
    // Nothing from one mode may show in the other: decoded media cached under one mode (cache hits
    // skip the backend's safe-mode check) and finished downloads (their file names name posts).
    QObject::connect(&backend, &panbooru::backend::Backend::changed, &app,
                     [&bridge](const QString &kind) {
                         if (kind != QLatin1String("safeMode"))
                             return;
                         MediaImageProvider::clearCache();
                         bridge.downloader()->clearFinished();
                     });

    QQmlApplicationEngine engine;
    engine.addImageProvider("api", new MediaImageProvider(&backend));
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        []() { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    // Dev only: PANBOORU_KIT=1 (or a demo name) opens the component gallery instead of booting.
    // Dev only: PANBOORU_AUTO_WORKSPACE=1 opens (or creates) a workspace without the picker.
    engine.rootContext()->setContextProperty("panbooruAutoWorkspace",
                                             qEnvironmentVariable("PANBOORU_AUTO_WORKSPACE"));
    // Dev only: PANBOORU_START_PAGE=settings (etc.) opens that page after sign-in.
    engine.rootContext()->setContextProperty("panbooruStartPage",
                                             qEnvironmentVariable("PANBOORU_START_PAGE"));
    engine.rootContext()->setContextProperty("panbooruKit", qEnvironmentVariable("PANBOORU_KIT"));
    // Dev only: PANBOORU_VIEWER_TEST=<search query> opens the viewer standalone on those posts
    // (optional PANBOORU_VIEWER_INDEX, PANBOORU_VIEWER_PASSWORD for a dev-server login).
    engine.rootContext()->setContextProperty(
        "panbooruViewerTest",
        QVariantMap{{"query", qEnvironmentVariable("PANBOORU_VIEWER_TEST")},
                    {"index", qEnvironmentVariable("PANBOORU_VIEWER_INDEX").toInt()},
                    {"password", qEnvironmentVariable("PANBOORU_VIEWER_PASSWORD")},
                    {"actions", qEnvironmentVariable("PANBOORU_VIEWER_ACTIONS")}});
    engine.loadFromModule("Panbooru", "Main");

    // Dev only: `--screenshot <file> [--screenshot-delay <ms>]` saves the window and quits.
    const QStringList args = app.arguments();
    if (const int shot = args.indexOf("--screenshot"); shot >= 0 && shot + 1 < args.size()) {
        const QString file = args.at(shot + 1);
        int delay = 2500;
        if (const int d = args.indexOf("--screenshot-delay"); d >= 0 && d + 1 < args.size())
            delay = args.at(d + 1).toInt();
        QTimer::singleShot(delay, &app, [&engine, file]() {
            if (auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0)))
                w->grabWindow().save(file);
            QCoreApplication::quit();
        });
    }
    return app.exec();
}
