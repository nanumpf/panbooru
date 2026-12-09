// panbooru-mockup <mockup.qml> <out.png>
// Loads a QML mockup that imports the compiled-in Panbooru module (Theme, components) and
// writes it to a PNG without showing a window. The root item sets its own width and height.
// Rendered at the screen's device pixel ratio (2x on Retina); QT_SCALE_FACTOR scales further.

#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

#include <QDir>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <cstdio>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "usage: panbooru-mockup <mockup.qml> <out.png>\n");
        return 2;
    }
    QQuickStyle::setStyle("Basic");

    // Controllers take their backend from the engine's AppContext; give them an empty library in
    // a scratch folder so nothing real is read or written.
    QTemporaryDir scratch;
    panbooru::backend::DataPaths paths;
    paths.root = scratch.filePath("data");
    paths.cache = scratch.filePath("cache");
    QDir().mkpath(paths.root);
    panbooru::backend::Backend backend(paths);
    QString error;
    if (!scratch.isValid() || !backend.open(&error)) {
        std::fprintf(stderr, "cannot open a scratch library: %s\n", qPrintable(error));
        return 1;
    }
    ApiBridge bridge(&backend);
    panbooru::app::AppContext context(&backend, &bridge);

    QQuickView view;
    panbooru::app::AppContext::attach(view.engine(), &context);
    view.setColor(QColor("#0c0d10"));
    view.setResizeMode(QQuickView::SizeViewToRootObject);
    view.setSource(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
    if (view.status() != QQuickView::Ready) {
        for (const auto &e : view.errors())
            std::fprintf(stderr, "%s\n", qPrintable(e.toString()));
        return 1;
    }
    const QString out = QString::fromLocal8Bit(argv[2]);
    view.setFlags(Qt::FramelessWindowHint);
    view.setOpacity(0.0); // exposed (so shaders and text render) but invisible on screen
    view.setPosition(0, 0);
    view.show();
    // Give async images and layouts a moment.
    QTimer::singleShot(700, &app, [&] {
        const QImage img = view.grabWindow();
        if (img.isNull() || !img.save(out)) {
            std::fprintf(stderr, "could not write %s\n", qPrintable(out));
            app.exit(1);
            return;
        }
        std::printf("%s %dx%d\n", qPrintable(out), img.width(), img.height());
        app.exit(0);
    });
    return app.exec();
}
