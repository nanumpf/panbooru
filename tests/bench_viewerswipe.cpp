// GUI-thread cost of a trackpad swipe, and of an arrow-key step, in the real Viewer. Not part of the default ctest run
// (label "bench"):
//
//   ctest --preset bench -R viewerswipe     (or ./build/dev/tests/bench_viewerswipe)
//
// Loads Viewer.qml offscreen over N synthetic library posts (40 tags each; no media, no network) and drives
// swipes through its wheel entry point: the drag start (ScrollBegin and the updates that lock the
// axis), the lift-off (ScrollEnd: the slide starts) and the landing (the slide's end: the viewer
// moves to the neighbor); and Right-arrow key presses (the key event itself, then the work it
// leaves queued for the event loop). Prints the mean time of each phase per post count. Every phase runs
// inside one frame, so anything near the frame budget (8.3 ms at 120 Hz) drops a frame.

#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"

#include <QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>

#include <cstdio>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

namespace
{
constexpr int kSwipes = 40;

constexpr const char *kScene = R"(import QtQuick
import Panbooru
Item {
    id: host
    width: 1600; height: 1000
    property int count: 0
    property var posts: []
    function makePosts(n) {
        const out = [];
        for (let i = 0; i < n; ++i) {
            const tags = [];
            for (let t = 0; t < 40; ++t)
                tags.push("tag_name_" + t);
            out.push({ id: "g" + i, remoteId: "" + i, width: 2000, height: 3000, tags: tags,
                       mediaRef: "i:item" + i, hasNotes: false, rating: "general", score: 10, kind: "image",
                       mediaType: "image/jpeg", postedAt: 1700000000 });
        }
        return out;
    }
    Component.onCompleted: posts = makePosts(count)
    function wheel(phase, dx) {
        viewer.handleWheel({ phase: phase, pixelDelta: Qt.point(dx, 0), angleDelta: Qt.point(0, 0),
                             inverted: true, modifiers: Qt.NoModifier });
    }
    function dragStart() {
        wheel(Qt.ScrollBegin, 0);
        for (let k = 0; k < 3; ++k)
            wheel(Qt.ScrollUpdate, -30);
    }
    function release() {
        wheel(Qt.ScrollUpdate, -300);
        wheel(Qt.ScrollUpdate, -300);
        wheel(Qt.ScrollEnd, 0);
    }
    function land() { viewer.landSwipe(); }
    // The slide's last pixels play out (not measured): the next swipe starts from rest.
    function rest() { viewer.cancelSwipe(); }
    readonly property int at: viewer.index
    Viewer {
        id: viewer
        anchors.fill: parent
        posts: host.posts
        index: Math.floor(host.count / 2)
        source: "favorites"
        viewKey: "bench"
        onIndexMoved: i => index = i
    }
}
)";
} // namespace

class BenchViewerSwipe : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    // Anything the viewer asks Gelbooru (tag kinds) gets an empty answer from here.
    FakeHttpServer m_server{[](const FakeRequest &) { return FakeResponse::json(200, "[]"); }};
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;

    /// The scene over `count` posts, shown in `window`, the viewer open and settled.
    QQuickItem *load(QQuickWindow &window, int count, std::unique_ptr<QObject> &object)
    {
        window.resize(1600, 1000);
        QQmlComponent component(m_engine.get());
        component.setData(kScene, QUrl::fromLocalFile(m_dir.filePath("bench.qml")));
        object.reset(component.beginCreate(m_engine->rootContext()));
        if (!object) {
            qWarning("%s", qPrintable(component.errorString()));
            return nullptr;
        }
        object->setProperty("count", count);
        component.completeCreate();
        auto *host = qobject_cast<QQuickItem *>(object.get());
        host->setParentItem(window.contentItem());
        window.show();
        QTest::qWait(100); // the viewer decides its open (callLater) and settles
        return host;
    }

    static double call(QObject *object, const char *method)
    {
        QElapsedTimer timer;
        timer.start();
        QMetaObject::invokeMethod(object, method);
        return timer.nsecsElapsed() / 1e6;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        panbooru::backend::DataPaths paths;
        paths.root = m_dir.filePath("data");
        paths.cache = m_dir.filePath("cache");
        QDir().mkpath(paths.root);
        m_backend = std::make_unique<panbooru::backend::Backend>(paths);
        QString error;
        QVERIFY2(m_backend->open(&error), qPrintable(error));
        qobject_cast<panbooru::backend::GelbooruFetcher *>(m_backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(m_server.baseUrl()));
        m_bridge = std::make_unique<ApiBridge>(m_backend.get());
        m_context = std::make_unique<panbooru::app::AppContext>(m_backend.get(), m_bridge.get());
        m_engine = std::make_unique<QQmlEngine>();
        panbooru::app::AppContext::attach(m_engine.get(), m_context.get());
    }

    void cleanupTestCase()
    {
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    void swipe_data()
    {
        QTest::addColumn<int>("count");
        for (int n : {300, 1000, 3000})
            QTest::addRow("%d posts", n) << n;
    }

    void arrows_data() { swipe_data(); }

    void arrows()
    {
        QFETCH(int, count);
        QQuickWindow window;
        std::unique_ptr<QObject> object;
        QQuickItem *host = load(window, count, object);
        QVERIFY(host);
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const int from = host->property("at").toInt();
        double key = 0, queued = 0;
        for (int i = 0; i < kSwipes; ++i) {
            QElapsedTimer timer;
            timer.start();
            QTest::keyPress(&window, Qt::Key_Right);
            key += timer.nsecsElapsed() / 1e6;
            timer.restart();
            QCoreApplication::processEvents();
            queued += timer.nsecsElapsed() / 1e6;
            QTest::keyRelease(&window, Qt::Key_Right);
            QCoreApplication::processEvents();
        }
        QCOMPARE(host->property("at").toInt(), from + kSwipes); // every key press stepped
        std::printf("viewerarrows %5d posts: key press %6.2f ms   queued after it %6.2f ms\n", count,
                    key / kSwipes, queued / kSwipes);
        std::fflush(stdout);
        host->setParentItem(nullptr);
    }

    void swipe()
    {
        QFETCH(int, count);
        QQuickWindow window;
        std::unique_ptr<QObject> object;
        QQuickItem *host = load(window, count, object);
        QVERIFY(host);

        const int from = host->property("at").toInt();
        double start = 0, release = 0, land = 0;
        for (int i = 0; i < kSwipes; ++i) {
            start += call(host, "dragStart");
            release += call(host, "release");
            land += call(host, "land");
            QMetaObject::invokeMethod(host, "rest");
            QCoreApplication::processEvents();
        }
        QCOMPARE(host->property("at").toInt(), from + kSwipes); // every swipe landed
        std::printf("viewerswipe %5d posts: drag start %6.2f ms   lift-off %6.2f ms   landing %6.2f ms\n",
                    count, start / kSwipes, release / kSwipes, land / kSwipes);
        std::fflush(stdout);
        host->setParentItem(nullptr);
    }
};

QTEST_MAIN(BenchViewerSwipe)
#include "bench_viewerswipe.moc"
