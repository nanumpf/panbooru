#include "apibridge.h"
#include "mediaimageprovider.h"

#include "backend/backend.h"
#include "net/apiclient.h"
#include "backend/log.h"

#include <QDir>
#include <QGuiApplication>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

int main(int argc, char *argv[])
{
    panbooru::net::installRedactingMessageHandler();

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName("Panbooru");
    QGuiApplication::setOrganizationName("Panbooru");
    QGuiApplication::setOrganizationDomain("panbooru.local");

    // The UI is fully custom-themed on top of the Basic style (see docs/PORT-PLAN.md, D5).
    QQuickStyle::setStyle("Basic");

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);
    // PANBOORU_COOKIE_FILE overrides the cookie location (dev: one file per server, since
    // cookies are not scoped by port).
    const QString cookieFile = qEnvironmentVariableIsSet("PANBOORU_COOKIE_FILE")
                                   ? qEnvironmentVariable("PANBOORU_COOKIE_FILE")
                                   : dataDir + "/cookies";
    panbooru::net::ApiClient client(cookieFile);

    // Environment override first (dev and tests), then the saved setting.
    const QString envUrl = qEnvironmentVariable("PANBOORU_SERVER_URL");
    const QString saved = QSettings().value("server/url").toString();
    if (!envUrl.isEmpty())
        client.setServerUrl(QUrl::fromUserInput(envUrl));
    else if (!saved.isEmpty())
        client.setServerUrl(QUrl::fromUserInput(saved));

    auto *cache = new QNetworkDiskCache(&client);
    cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
                             "/media");
    cache->setMaximumCacheSize(qint64(1024) * 1024 * 1024);
    client.network()->setCache(cache);

    panbooru::backend::DataPaths paths;
    paths.root = qEnvironmentVariableIsSet("PANBOORU_DATA_DIR")
                     ? qEnvironmentVariable("PANBOORU_DATA_DIR")
                     : dataDir;
    paths.cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    panbooru::backend::Backend backend(paths);
    QString backendError;
    if (!backend.open(&backendError)) {
        qCritical().noquote() << "Cannot open library:" << backendError;
        return 1;
    }

    ApiBridge bridge(&client, &backend);
    ApiBridge::setInstance(&bridge);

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
