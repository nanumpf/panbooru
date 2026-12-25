#include "apibridge.h"
#include "appcontext.h"
#include "backupcontroller.h"
#include "devreload.h"
#include "mediaimageprovider.h"

#include "backend/backend.h"
#include "backend/jobs/backup.h"
#include "backendaccess.h"
#include "backend/log.h"
#include "backend/source/boorusetup.h"

#include <QColor>
#include <QDir>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHash>
#include <QIcon>
#include <QLockFile>
#include <QPainter>
#include <QPixmap>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTimer>

#include <algorithm>
#include <climits>
#include <memory>

#if defined(Q_OS_UNIX)
#include <sys/resource.h>
#endif

// The `Panbooru` module lives in the panbooru_app static library.
Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

namespace
{
/// macOS starts GUI processes with a soft limit of 256 descriptors. Every Qt worker thread holds
/// a wakeup pipe and every transfer a socket, so a busy gallery can come close; past the limit
/// Qt aborts when it starts the next thread. Raise the soft limit towards the hard one.
void raiseOpenFileLimit()
{
#if defined(Q_OS_UNIX)
    rlimit limit{};
    if (getrlimit(RLIMIT_NOFILE, &limit) != 0)
        return;
    rlim_t wanted = 8192;
#if defined(OPEN_MAX)
    wanted = std::min<rlim_t>(wanted, OPEN_MAX); // macOS refuses more than OPEN_MAX
#endif
    if (limit.rlim_max != RLIM_INFINITY)
        wanted = std::min(wanted, limit.rlim_max);
    if (limit.rlim_cur >= wanted)
        return;
    limit.rlim_cur = wanted;
    setrlimit(RLIMIT_NOFILE, &limit);
#endif
}

/// Dev only: the name of the git worktree this debug build comes from (see src/app/CMakeLists.txt),
/// empty for the main checkout and for release builds.
QString devLabel()
{
#ifdef PANBOORU_DEV_LABEL
    return QStringLiteral(PANBOORU_DEV_LABEL);
#else
    return {};
#endif
}

/// Dev only: an app icon (the Dock tile on macOS) in a colour of its own with the worktree's name
/// on it, one word per line. A trailing hash suffix ("-7394a0") is left off the icon.
QIcon devLabelIcon(const QString &label)
{
    constexpr int size = 512;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor color = QColor::fromHsv(int(qHash(label) % 360), 170, 190);
    const QRectF tile(size * 0.1, size * 0.1, size * 0.8, size * 0.8);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawRoundedRect(tile, size * 0.18, size * 0.18);

    QString text = label;
    text.remove(QRegularExpression(QStringLiteral("-[0-9a-f]{6}$")));
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[-_ ]+")),
                                         Qt::SkipEmptyParts);
    if (lines.isEmpty())
        return QIcon(pixmap);
    QFont font;
    font.setBold(true);
    font.setPixelSize(100);
    const QFontMetricsF metrics(font);
    qreal widest = 0;
    for (const QString &line : lines)
        widest = std::max(widest, metrics.horizontalAdvance(line));
    const QRectF area = tile.adjusted(size * 0.07, size * 0.07, -size * 0.07, -size * 0.07);
    const qreal scale =
        std::min({1.4, area.width() / widest, area.height() / (metrics.height() * lines.size())});
    font.setPixelSize(std::max(1, int(100 * scale)));
    p.setFont(font);
    p.setPen(Qt::white);
    p.drawText(area, Qt::AlignCenter, lines.join(QLatin1Char('\n')));
    return QIcon(pixmap);
}
/// Shows a message in a native dialog before there is a library or a window, until the user
/// dismisses it.
void showNotice(const QString &text, const QString &details)
{
    QQmlApplicationEngine notice;
    notice.setInitialProperties({{"text", text}, {"informativeText", details}});
    notice.loadData(QByteArrayLiteral(
        "import Qt.labs.platform\n"
        "MessageDialog { buttons: MessageDialog.Ok; onAccepted: Qt.quit(); onRejected: Qt.quit() }"));
    if (notice.rootObjects().isEmpty())
        return;
    // Opened once the text is set and the event loop runs.
    QMetaObject::invokeMethod(notice.rootObjects().first(), "open", Qt::QueuedConnection);
    QCoreApplication::exec();
}
} // namespace

int main(int argc, char *argv[])
{
    panbooru::backend::installRedactingMessageHandler();
    raiseOpenFileLimit();

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName("Panbooru");
    QGuiApplication::setOrganizationName("Panbooru");
    QGuiApplication::setOrganizationDomain("panbooru.local");
    if (const QString label = devLabel(); !label.isEmpty())
        QGuiApplication::setWindowIcon(devLabelIcon(label));
#ifdef PANBOORU_WINDOW_ICON
    else
        QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/panbooru.svg")));
    // Wayland takes the icon from the launcher entry of this name (packaging/panbooru.desktop).
    QGuiApplication::setDesktopFileName(QStringLiteral("panbooru"));
#endif

    // The UI is fully custom-themed on top of the Basic style (see docs/PORT-PLAN.md, D5).
    QQuickStyle::setStyle("Basic");
#ifdef Q_OS_ANDROID
    // The app is always dark: light status and navigation bar icons whatever the system setting.
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);
    panbooru::backend::DataPaths paths;
    paths.root = qEnvironmentVariableIsSet("PANBOORU_DATA_DIR")
                     ? qEnvironmentVariable("PANBOORU_DATA_DIR")
                     : dataDir;
    paths.cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);

    // One process owns the library (there are no workspace leases any more). The lock goes
    // before the database is opened. A restart for a restore waits for the old process to let go.
    QDir().mkpath(paths.root);
    const bool restoring = panbooru::backend::jobs::restorePending(paths);
    QLockFile instanceLock(paths.root + "/panbooru.lock");
    if (!instanceLock.tryLock(restoring ? 30000 : 0)) {
        qCritical().noquote() << "Panbooru is already running with this library. Close the other "
                                 "window first.";
        showNotice(QStringLiteral("Panbooru is already running"),
                   QStringLiteral("Another Panbooru is using this library. Close it first."));
        return 1;
    }

    // A restore scheduled from Settings replaces the library before anything opens it.
    QString restoreOutcome; // for the message when the library then can't be opened
    if (restoring) {
        panbooru::backend::jobs::BackupResult restored;
        QSettings settings; // the backup's interface preferences come back too
        if (panbooru::backend::jobs::applyPendingRestore(paths, &restored, &settings)) {
            if (restored.ok)
                qInfo().noquote() << "Restored the library from a backup;" << restored.originals
                                  << "originals";
            else
                qWarning().noquote() << "Restore failed:" << restored.error;
            BackupController::setStartupRestore(restored);
            restoreOutcome =
                restored.ok ? QStringLiteral("\n\nIt was just restored from %1.").arg(restored.folder)
                            : QStringLiteral("\n\nThe restore did not finish: %1").arg(restored.error);
            if (!restored.replaced.isEmpty())
                restoreOutcome += (restored.ok ? QStringLiteral(" The previous library is in %1.")
                                               : QStringLiteral(" Part of the previous library is "
                                                                "still in %1."))
                                      .arg(restored.replaced);
        }
    }

    panbooru::backend::Backend backend(paths);
    QString backendError;
    if (!backend.open(&backendError)) {
        qCritical().noquote() << "Cannot open library:" << backendError;
        showNotice(QStringLiteral("Panbooru can't open its library"), backendError + restoreOutcome);
        return 1;
    }

    // Safe mode fails closed until a workspace is claimed; claim/create set the workspace's real
    // value (docs/SAFE-MODE-PLAN.md §3).
    backend.setSafeMode(true);
    // Boorus without an icon (Gelbooru's, or one that failed when it was added) get one fetched
    // in the background; a failure leaves the letter tile.
    if (auto *setup = backend.service<panbooru::backend::BooruSetup>())
        setup->fetchMissingIcons();

    ApiBridge bridge(&backend);
    // What every QML engine below works on (no process-wide singletons).
    panbooru::app::AppContext context(&backend, &bridge);
    // Nothing from one mode may show in the other: decoded media cached under one mode (cache hits
    // skip the backend's safe-mode check) and downloads (their file names name posts; running ones
    // complete unannounced).
    QObject::connect(&backend, &panbooru::backend::Backend::changed, &app,
                     [&bridge](const QString &kind) {
                         if (kind != QLatin1String("safeMode"))
                             return;
                         MediaImageProvider::clearCache();
                         bridge.downloader()->forgetAll();
                     });

    // Closing the last window quits gracefully: running downloads get a grace period, the rest
    // are requeued, then the app quits. (A direct quit, such as Cmd+Q, stops them at once when
    // the backend is destroyed.)
    bool reloadingQml = false;
    bool quitting = false;
    QGuiApplication::setQuitOnLastWindowClosed(false);
    QObject::connect(&app, &QGuiApplication::lastWindowClosed, &app, [&]() {
        if (reloadingQml || quitting)
            return;
        quitting = true;
        backend.shutdownGracefully([] { QCoreApplication::quit(); });
    });

    // Dev only: live QML and the reload/quit command channel (tools/dev/reload).
    DevReloader dev;
    std::unique_ptr<QQmlApplicationEngine> engine;
    const auto loadEngine = [&engine, &dev, &backend, &context, restoring](bool exitOnFailure) {
        engine = std::make_unique<QQmlApplicationEngine>();
        panbooru::app::AppContext::attach(engine.get(), &context);
        dev.attach(engine.get());
        engine->addImageProvider("api", new MediaImageProvider(&backend));
        if (exitOnFailure)
            QObject::connect(
                engine.get(), &QQmlApplicationEngine::objectCreationFailed, qApp,
                []() { QCoreApplication::exit(1); }, Qt::QueuedConnection);
        QQmlContext *context = engine->rootContext();
        // Dev only: PANBOORU_KIT=1 (or a demo name) opens the component gallery instead of booting.
        // Dev only: PANBOORU_AUTO_WORKSPACE=1 opens (or creates) a workspace without the picker.
        context->setContextProperty("panbooruAutoWorkspace",
                                    qEnvironmentVariable("PANBOORU_AUTO_WORKSPACE"));
        // Dev only: PANBOORU_START_PAGE=settings (etc.) opens that page once the library is up.
        // After a restore the app opens on its outcome in Settings.
        context->setContextProperty("panbooruStartPage",
                                    qEnvironmentVariableIsSet("PANBOORU_START_PAGE")
                                        ? qEnvironmentVariable("PANBOORU_START_PAGE")
                                        : restoring ? QStringLiteral("settings#backup") : QString());
        context->setContextProperty("panbooruKit", qEnvironmentVariable("PANBOORU_KIT"));
        // Dev only: the worktree a debug build comes from, shown in the window title.
        context->setContextProperty("panbooruDevLabel", devLabel());
        // Dev only: PANBOORU_VIEWER_TEST=<search query> opens the viewer standalone on those posts
        // (optional PANBOORU_VIEWER_INDEX, PANBOORU_VIEWER_ACTIONS).
        context->setContextProperty(
            "panbooruViewerTest",
            QVariantMap{{"query", qEnvironmentVariable("PANBOORU_VIEWER_TEST")},
                        {"index", qEnvironmentVariable("PANBOORU_VIEWER_INDEX").toInt()},
                        {"actions", qEnvironmentVariable("PANBOORU_VIEWER_ACTIONS")}});
        engine->loadFromModule("Panbooru", "Main");
        return !engine->rootObjects().isEmpty();
    };
    dev.report(QStringLiteral("launch"), loadEngine(true));

    // A reload replaces the whole engine so QML singletons start over too; the window keeps its
    // place. A failed load leaves no window (the errors go to the status file and the log) until
    // the next reload.
    QObject::connect(&dev, &DevReloader::reloadRequested, &app, [&](const QString &id) {
        QRect geometry;
        Qt::WindowStates states;
        if (auto *w = qobject_cast<QQuickWindow *>(engine->rootObjects().value(0))) {
            geometry = w->geometry();
            states = w->windowStates();
        }
        reloadingQml = true; // the old window closing is not a quit
        engine.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const bool ok = loadEngine(false);
        if (auto *w = qobject_cast<QQuickWindow *>(engine->rootObjects().value(0));
            w && geometry.isValid()) {
            w->setGeometry(geometry);
            w->setWindowStates(states);
        }
        reloadingQml = false;
        dev.report(id, ok);
        qInfo().noquote() << (ok ? "QML reloaded" : "QML reload failed");
    });
    QObject::connect(&dev, &DevReloader::quitRequested, &app, [&dev](const QString &id) {
        dev.report(id, true);
        QCoreApplication::quit();
    });

    // Dev only: `--screenshot <file> [--screenshot-delay <ms>]` saves the window and quits.
    const QStringList args = app.arguments();
    if (const int shot = args.indexOf("--screenshot"); shot >= 0 && shot + 1 < args.size()) {
        const QString file = args.at(shot + 1);
        int delay = 2500;
        if (const int d = args.indexOf("--screenshot-delay"); d >= 0 && d + 1 < args.size())
            delay = args.at(d + 1).toInt();
        QTimer::singleShot(delay, &app, [&engine, file]() {
            if (auto *w = qobject_cast<QQuickWindow *>(engine->rootObjects().value(0)))
                w->grabWindow().save(file);
            QCoreApplication::quit();
        });
    }
    const int code = app.exec();
    engine.reset(); // before the backend and the reloader it uses
    return code;
}
