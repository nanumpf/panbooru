// The viewer's open/close flight between a gallery tile and the image
// (docs/superpowers/specs/2026-12-14-gesture-physics-design.md): it lands, it turns around when
// the viewer is closed mid-open, and a close can be turned back into an open. Also the zoom with
// the details panel open, and how a trackpad swipe ends. Real Viewer.qml,
// offscreen, over synthetic posts (no media, no network).

#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"

#include <QtTest>

#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

namespace
{
constexpr const char *kScene = R"(import QtQuick
import Panbooru
Item {
    id: host
    width: 1200; height: 800
    property var posts: []
    Component.onCompleted: {
        const out = [];
        for (let i = 0; i < 5; ++i)
            out.push({ id: "g" + i, remoteId: "" + i, width: 2000, height: 3000, tags: ["a"],
                       mediaRef: "i:item" + i, hasNotes: false, rating: "general", score: 10, kind: "image",
                       mediaType: "image/jpeg", postedAt: 1700000000 });
        posts = out;
    }
    // A gallery with one tile, the flight's origin and destination.
    Item {
        id: gallery
        anchors.fill: parent
        function tileItem(id) { return tile; }
        Item {
            id: tile
            x: 100; y: 500; width: 160; height: 200
            property size thumbSize: Qt.size(160, 200)
            property string thumbSource: ""
        }
    }
    readonly property string phase: viewer.morphPhase
    property alias viewer: viewer
    function armQuick(id, name) { Selection.setQuickTarget("flight", id, name); }
    function quickTargetId() { return Selection.quickTarget("flight").id || ""; }
    readonly property bool closing: viewer.closing
    readonly property real t: viewer.morphT
    readonly property real tileOpacity: tile.opacity
    property int closed: 0
    /// The largest morphT seen since `watch()`.
    property real peak: 0
    property bool watching: false
    onTChanged: if (watching) peak = Math.max(peak, t)
    function watch() { peak = t; watching = true; }
    function requestClose() { viewer.requestClose(); }
    function reopen() { viewer.reopen(); }
    function closeTop() { return Layers.closeTop(); }
    readonly property real scale: viewer.stage.zoom.scale
    readonly property real areaWidth: viewer.stage.zoom.areaWidth
    readonly property bool zoomMoving: viewer.stage.zoom.moving
    readonly property real reserved: viewer.reserved
    function toggleDetails() { viewer.toggleDetails(); }
    function doubleClick(x, y) { viewer.stage.zoom.doubleClick(x, y); }
    // A swipe let go at `x` (px) with the post moving at `velocity` (px per ms).
    property int moved: -1
    property real swipeMost: 0
    readonly property real slideX: viewer.slideX
    readonly property bool sliding: viewer.swipeAnimating
    readonly property real span: viewer.swipeSpan
    onSlideXChanged: swipeMost = Math.max(swipeMost, slideX)
    function letGo(x, step, velocity) {
        viewer.slideX = x;
        swipeMost = x;
        viewer.swipeReleased(step, velocity);
    }
    /// Where post `i` is drawn (its offset from its resting place) while it is the current post
    /// or a neighbor of it.
    function where(i) {
        const at = viewer.index;
        return viewer.slideX + (i === at ? 0 : i > at ? viewer.swipeSpan : -viewer.swipeSpan);
    }
    /// Where the stage draws the current post.
    readonly property real stageX: viewer.stage.slideX
    function slideTo(x) { viewer.slideX = x; }
    function wheel(phase, dx) {
        viewer.handleWheel({ phase: phase, pixelDelta: Qt.point(dx, 0), angleDelta: Qt.point(0, 0),
                             inverted: true, modifiers: Qt.NoModifier });
    }
    // Something clickable under the viewer, as the sidebar's New search and the tiles are.
    property int belowTaps: 0
    Item {
        anchors.fill: parent
        TapHandler { onTapped: host.belowTaps += 1 }
    }
    /// The middle of the image flying between the tile and the stage.
    function flyingCenter() {
        const a = viewer._morphFrom, b = viewer._morphTo || a, t = viewer.morphT;
        return Qt.point(a.left + (b.left - a.left) * t + (a.width + (b.width - a.width) * t) / 2,
                        a.top + (b.top - a.top) * t + (a.height + (b.height - a.height) * t) / 2);
    }
    // A second viewer hosted the way ExplorePage hosts it: posts and index handed over once it
    // exists, the index still naming the post viewed before until the workspace catches up.
    property int hostedIndex: 0
    property var hostedShown: []
    Loader {
        id: hosted
        anchors.fill: parent
        active: false
        sourceComponent: Viewer { source: "gelbooru"; viewKey: "hosted" }
        onLoaded: {
            const v = item;
            v.currentChanged.connect(() => {
                if (v.current)
                    host.hostedShown = host.hostedShown.concat([v.current.id]);
            });
            v.posts = Qt.binding(() => host.posts);
            v.index = Qt.binding(() => host.hostedIndex);
        }
    }
    function openHosted(stale, wanted) {
        hostedIndex = stale;
        hosted.active = true;
        hostedIndex = wanted;
    }
    Viewer {
        id: viewer
        anchors.fill: parent
        gallery: gallery
        posts: host.posts
        index: 2
        source: "favorites"
        viewKey: "flight"
        onCloseRequested: host.closed += 1
        onIndexMoved: i => host.moved = i
    }
}
)";
} // namespace

class TstViewerFlight : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    FakeHttpServer m_server{[](const FakeRequest &) { return FakeResponse::json(200, "[]"); }};
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<QQuickWindow> m_window;
    std::unique_ptr<QObject> m_object;
    QQuickItem *m_host = nullptr;

    QString phase() const { return m_host->property("phase").toString(); }
    bool closing() const { return m_host->property("closing").toBool(); }
    double t() const { return m_host->property("t").toDouble(); }
    int closed() const { return m_host->property("closed").toInt(); }
    void letGo(double x, int step, double velocity)
    {
        QMetaObject::invokeMethod(m_host, "letGo", Q_ARG(QVariant, x), Q_ARG(QVariant, step),
                                  Q_ARG(QVariant, velocity));
    }
    double where(int post)
    {
        QVariant x;
        QMetaObject::invokeMethod(m_host, "where", Q_RETURN_ARG(QVariant, x),
                                  Q_ARG(QVariant, post));
        return x.toDouble();
    }
    void wheel(Qt::ScrollPhase phase, double dx)
    {
        QMetaObject::invokeMethod(m_host, "wheel", Q_ARG(QVariant, int(phase)),
                                  Q_ARG(QVariant, dx));
    }
    /// The post shown by a swipe's preview ("" while it is hidden).
    QString previewed(const char *name) const
    {
        const auto *item = m_host->findChild<QQuickItem *>(QLatin1String(name));
        if (!item || !item->isVisible())
            return {};
        return item->property("post").toMap().value("id").toString();
    }
    bool escape()
    {
        QVariant closedOne;
        QMetaObject::invokeMethod(m_host, "closeTop", Q_RETURN_ARG(QVariant, closedOne));
        return closedOne.toBool();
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
        m_object.reset();
        m_window.reset();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    // A fresh viewer, opening.
    void init()
    {
        // A broken binding leaves the motion intact and only the picture wrong.
        QTest::failOnWarning(
            QRegularExpression(QStringLiteral("TypeError|ReferenceError|Binding loop")));
        m_window = std::make_unique<QQuickWindow>();
        m_window->resize(1200, 800);
        QQmlComponent component(m_engine.get());
        component.setData(kScene, QUrl::fromLocalFile(m_dir.filePath("flight.qml")));
        m_object.reset(component.create());
        QVERIFY2(m_object, qPrintable(component.errorString()));
        m_host = qobject_cast<QQuickItem *>(m_object.get());
        QVERIFY(m_host);
        m_host->setParentItem(m_window->contentItem());
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    void cleanup()
    {
        m_object.reset();
        m_window.reset();
    }

    void opensFromTheTileAndCloses()
    {
        QTRY_COMPARE_WITH_TIMEOUT(phase(), QStringLiteral("enter"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(t() > 0 && t() < 1, 2000); // it flies, it does not jump
        QTRY_COMPARE_WITH_TIMEOUT(phase(), QString(), 3000);
        QCOMPARE(t(), 1.0);
        QVERIFY(escape());
        QVERIFY(closing());
        QCOMPARE(phase(), QStringLiteral("leave"));
        QTRY_COMPARE_WITH_TIMEOUT(closed(), 1, 3000);
        QCOMPARE(t(), 0.0);
        QCOMPARE(m_host->property("tileOpacity").toDouble(), 1.0);
    }

    // The viewer's album picker offers quick add for the viewer's view. With a quick add album,
    // S toggles the post in it instead; an album that is gone disarms and opens the picker.
    void quickAddInTheViewer()
    {
        QTRY_COMPARE_WITH_TIMEOUT(phase(), QString(), 3000);
        auto *viewer = m_host->property("viewer").value<QQuickItem *>();
        QVERIFY(viewer);
        QMetaObject::invokeMethod(viewer, "toggleAlbum", Q_ARG(QVariant, false));
        auto *picker = viewer->property("_pickerObj").value<QObject *>();
        QVERIFY(picker);
        QTRY_VERIFY(picker->property("opened").toBool());
        QCOMPARE(picker->property("viewId").toString(), QStringLiteral("flight"));
        QVERIFY(picker->property("targetable").toBool());
        QMetaObject::invokeMethod(viewer, "toggleAlbum", Q_ARG(QVariant, false));
        QTRY_VERIFY(!picker->property("visible").toBool());

        QMetaObject::invokeMethod(m_host, "armQuick", Q_ARG(QVariant, "gone-album"), Q_ARG(QVariant, "Cats"));
        QTRY_COMPARE(viewer->property("quickTargetId").toString(), QStringLiteral("gone-album"));
        QMetaObject::invokeMethod(viewer, "toggleAlbum", Q_ARG(QVariant, false));
        QVERIFY(!picker->property("opened").toBool()); // S went to quick add, not the picker
        QTRY_VERIFY(picker->property("opened").toBool());
        QVariant id;
        QMetaObject::invokeMethod(m_host, "quickTargetId", Q_RETURN_ARG(QVariant, id));
        QCOMPARE(id.toString(), QString());
        QMetaObject::invokeMethod(picker, "closeExplicit");
        QTRY_VERIFY(!picker->property("visible").toBool());
    }

    // The flight lands (and the viewer acts on it) no later than the 420 ms animation it replaced.
    void flightIsNotSlowerThanBefore()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase() == QLatin1String("enter") && t() > 0, 2000);
        QElapsedTimer timer;
        timer.start();
        // Looks after every event: QTRY_* looks only every so often, which adds up to 50 ms.
        while (t() != 1.0 && timer.elapsed() < 3000)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 100);
        const qint64 took = timer.elapsed();
        QCOMPARE(t(), 1.0);
        QVERIFY2(took <= 470, qPrintable(QString::number(took)));
    }

    void closeDuringOpenTurnsAround()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase() == QLatin1String("enter") && t() > 0.2, 2000);
        const double at = t();
        QVERIFY(at < 0.95);
        QMetaObject::invokeMethod(m_host, "watch");
        QMetaObject::invokeMethod(m_host, "requestClose");
        QCOMPARE(phase(), QStringLiteral("leave"));
        QCOMPARE(t(), at); // from where it is: no jump to the full image
        QTRY_COMPARE_WITH_TIMEOUT(closed(), 1, 3000);
        // It may carry on a little before turning, but never to the image.
        QVERIFY(m_host->property("peak").toDouble() < at + 0.2);
        QCOMPARE(phase(), QString());
        QCOMPARE(m_host->property("tileOpacity").toDouble(), 1.0);
    }

    void reopenDuringCloseThenEscapeStillCloses()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        QVERIFY(escape());
        QTRY_VERIFY_WITH_TIMEOUT(t() < 0.8, 2000);
        QVERIFY(t() > 0);
        QMetaObject::invokeMethod(m_host, "reopen");
        QVERIFY(!closing());
        QCOMPARE(phase(), QStringLiteral("enter"));
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        QCOMPARE(closed(), 0);
        // The reopened viewer is a layer again: Escape reaches it.
        QVERIFY(escape());
        QVERIFY(closing());
        QTRY_COMPARE_WITH_TIMEOUT(closed(), 1, 3000);
    }

    // Clicks during the open and close flights stay in the viewer: the stage's and the flying
    // image's pointer handlers must not let a press through to handlers underneath.
    void flightsDoNotLetClicksThrough()
    {
        const QPoint middle(600, 400);
        const QPoint corner(1150, 750);
        QTRY_VERIFY_WITH_TIMEOUT(phase() == QLatin1String("enter") && t() > 0.1, 2000);
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, middle);
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, corner);
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        QCOMPARE(m_host->property("belowTaps").toInt(), 0);

        QVERIFY(escape());
        QTRY_VERIFY_WITH_TIMEOUT(t() < 0.9, 2000);
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, corner);
        QCOMPARE(m_host->property("belowTaps").toInt(), 0);
        QVERIFY(closing()); // a click off the flying image does not reopen
        // A click on the flying image still opens the post again.
        QVariant at;
        QMetaObject::invokeMethod(m_host, "flyingCenter", Q_RETURN_ARG(QVariant, at));
        QTest::mouseClick(m_window.get(), Qt::LeftButton, {}, at.toPointF().toPoint());
        QCOMPARE(m_host->property("belowTaps").toInt(), 0);
        QVERIFY(!closing());
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
    }

    // With the details panel open the image fits beside it; zooming in widens the image's area
    // to the whole viewer. The zoom spring must get to its goal through that.
    void doubleClickZoomsWithDetailsOpen()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        QMetaObject::invokeMethod(m_host, "toggleDetails");
        QTRY_VERIFY_WITH_TIMEOUT(m_host->property("reserved").toDouble() > 100, 2000);
        const double reserved = m_host->property("reserved").toDouble();
        QTRY_COMPARE_WITH_TIMEOUT(m_host->property("areaWidth").toDouble(), 1200 - reserved, 2000);
        const double fit = m_host->property("scale").toDouble();
        QVERIFY(fit < 1);
        QMetaObject::invokeMethod(m_host, "doubleClick", Q_ARG(QVariant, 300), Q_ARG(QVariant, 400));
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("zoomMoving").toBool(), 3000);
        QCOMPARE(m_host->property("scale").toDouble(), 1.0);
        QCOMPARE(m_host->property("areaWidth").toDouble(), 1200.0);
        // And back: at once, to the fit beside the panel.
        QMetaObject::invokeMethod(m_host, "doubleClick", Q_ARG(QVariant, 300), Q_ARG(QVariant, 400));
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("zoomMoving").toBool(), 3000);
        QTRY_COMPARE_WITH_TIMEOUT(m_host->property("scale").toDouble(), fit, 2000);
    }

    // With the details panel open a post enters and leaves at the window's right edge, not under
    // the see-through panel, and nothing moves when the swipe switches posts.
    void swipeWithDetailsOpenUsesTheWindowEdge()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        QMetaObject::invokeMethod(m_host, "toggleDetails");
        QTRY_VERIFY_WITH_TIMEOUT(m_host->property("span").toDouble() < 1000, 2000);
        QTest::qWait(300); // the panel has opened
        const double span = m_host->property("span").toDouble();
        auto *next = m_host->findChild<QQuickItem *>("swipeNext");
        auto *previous = m_host->findChild<QQuickItem *>("swipePrevious");
        QVERIFY(next && previous);
        const auto slideTo = [&](double x) {
            QMetaObject::invokeMethod(m_host, "slideTo", Q_ARG(QVariant, x));
        };
        const auto stageX = [&] { return m_host->property("stageX").toDouble(); };

        slideTo(-1);
        QVERIFY2(next->x() >= 1200, qPrintable(QString::number(next->x())));
        QCOMPARE(stageX(), -1.0);
        slideTo(-span);
        QVERIFY(qAbs(next->x()) < 0.001);
        slideTo(span);
        QVERIFY2(stageX() >= 1200, qPrintable(QString::number(stageX())));
        QVERIFY(qAbs(previous->x()) < 0.001);
        // The next post at some point of the slide, and the same point once it is the current one.
        slideTo(-span + 300);
        const double before = next->x();
        slideTo(300);
        QVERIFY(qAbs(stageX() - before) < 0.001);
        slideTo(0);
    }

    void swipeLandingFollowsTheFingers()
    {
        QFETCH(double, velocity);
        QFETCH(int, least);
        QFETCH(int, most);
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        QElapsedTimer timer;
        timer.start();
        letGo(-450, 1, velocity);
        QVERIFY(m_host->property("sliding").toBool());
        // Looks after every event: QTRY_* looks only every so often, which adds up to 50 ms.
        while (m_host->property("moved").toInt() != 3 && timer.elapsed() < 3000)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 100);
        const qint64 took = timer.elapsed();
        QCOMPARE(m_host->property("moved").toInt(), 3);
        QVERIFY2(took >= least && took <= most, qPrintable(QString::number(took)));
    }
    void swipeLandingFollowsTheFingers_data()
    {
        QTest::addColumn<double>("velocity");
        QTest::addColumn<int>("least");
        QTest::addColumn<int>("most");
        QTest::newRow("slow push") << -0.2 << 340 << 500;
        QTest::newRow("flick") << -6.0 << 150 << 310;
    }

    // Let go short of the threshold: it swings a little past rest, within the gap between the
    // posts (24 px), and stays on the post. Flicking it back does not swing it further than that.
    void swipeSpringsBackPastRest()
    {
        QFETCH(double, velocity);
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        letGo(-200, 0, velocity);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("sliding").toBool(), 3000);
        QCOMPARE(m_host->property("slideX").toDouble(), 0.0);
        QCOMPARE(m_host->property("moved").toInt(), -1);
        const double past = m_host->property("swipeMost").toDouble();
        QVERIFY2(past > 3 && past < 24, qPrintable(QString::number(past)));
    }
    void swipeSpringsBackPastRest_data()
    {
        QTest::addColumn<double>("velocity");
        QTest::newRow("at rest") << 0.0;
        QTest::newRow("flicked back") << 8.0;
    }

    // The slide creeps all the way in: no jump over the last few pixels.
    void swipeLandsWithoutAJump()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        letGo(-450, 1, -0.2);
        double last = where(3);
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 3000) {
            QTest::qWait(1);
            const double x = where(3);
            if (x == 0)
                break;
            QVERIFY2(x <= last, qPrintable(QString::number(x - last)));
            last = x;
        }
        QCOMPARE(where(3), 0.0);
        QVERIFY2(last < 2, qPrintable(QString::number(last)));
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("sliding").toBool(), 1000);
        QCOMPARE(m_host->property("moved").toInt(), 3);
    }

    // A new drag catches the slide where it is: the swipe counts, the post goes on from there
    // with the one it replaces still beside it, and it comes to rest.
    void newDragCatchesTheSlide()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        letGo(-450, 1, -0.2);
        QTRY_VERIFY_WITH_TIMEOUT(where(3) < 600, 1000);
        const double at = where(3);
        QVERIFY(at > 100);
        QCOMPARE(previewed("swipeNext"), QStringLiteral("g3"));
        wheel(Qt::ScrollBegin, 0);
        wheel(Qt::ScrollUpdate, -10); // the post moves 2x the fingers
        QCOMPARE(m_host->property("moved").toInt(), 3);
        QCOMPARE(where(3), at - 20);
        QCOMPARE(previewed("swipePrevious"), QStringLiteral("g2"));
        // Caught: it moves with the fingers only, not on by itself.
        QTest::qWait(100);
        QCOMPARE(where(3), at - 20);
        // The drag ends without a swipe of its own.
        wheel(Qt::ScrollEnd, 0);
        QVERIFY(where(3) > 50);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("sliding").toBool(), 3000);
        QCOMPARE(where(3), 0.0);
        QCOMPARE(m_host->property("moved").toInt(), 3);
    }

    // Fingers landing or resting (a gesture begins, then ends with no swipe) leave the slide
    // alone, also right after the release, as a flick's lift-off can; only a swipe catches it.
    void touchingDoesNotCatch()
    {
        QFETCH(bool, early);
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        letGo(-450, 1, -6.0);
        if (!early)
            QTRY_VERIFY_WITH_TIMEOUT(where(3) < 500, 1000);
        const double at = where(3);
        wheel(Qt::ScrollBegin, 0);
        wheel(Qt::ScrollUpdate, -2); // under the axis lock
        QVERIFY(m_host->property("sliding").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(where(3) < at - 20, 1000);
        wheel(Qt::ScrollEnd, 0);
        QTRY_COMPARE_WITH_TIMEOUT(m_host->property("moved").toInt(), 3, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("sliding").toBool(), 1000);
        QCOMPARE(where(3), 0.0);
    }
    void touchingDoesNotCatch_data()
    {
        QTest::addColumn<bool>("early");
        QTest::newRow("right after the release") << true;
        QTest::newRow("halfway") << false;
    }

    // A caught post let go without a swipe of its own goes on to the nearer post.
    void caughtAndLetGoGoesToTheNearerPost()
    {
        QFETCH(bool, early);
        QFETCH(int, lands);
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        letGo(-450, 1, -0.2);
        if (!early)
            QTRY_VERIFY_WITH_TIMEOUT(where(3) < 500, 1000);
        wheel(Qt::ScrollBegin, 0);
        wheel(Qt::ScrollUpdate, -10); // past the axis lock
        const double at = where(3);
        QTest::qWait(100);
        QCOMPARE(where(3), at);
        wheel(Qt::ScrollEnd, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_host->property("slideX").toDouble() == 0
                                     && !m_host->property("sliding").toBool(), 3000);
        QCOMPARE(m_host->property("moved").toInt(), lands);
    }
    void caughtAndLetGoGoesToTheNearerPost_data()
    {
        QTest::addColumn<bool>("early");
        QTest::addColumn<int>("lands");
        QTest::newRow("near the new post") << false << 3;
        // Caught before it is halfway: the swipe switched to post 3 and goes back to post 2.
        QTest::newRow("near the old post") << true << 2;
    }

    // A catch on the way to the last (or first) post: switching there takes the neighbor on that
    // side away, which must not move the post. Pushing it on to its place follows the fingers
    // (no rubber band, although there is no post beyond it), and it comes to rest there.
    void catchOnTheWayToTheEnd()
    {
        QFETCH(int, dir);
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        const int first = 2 + dir;
        const int end = 2 + 2 * dir;
        letGo(-dir * 450, dir, -dir * 6.0);
        QTRY_COMPARE_WITH_TIMEOUT(m_host->property("moved").toInt(), first, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("sliding").toBool(), 3000);
        letGo(-dir * 450, dir, -dir * 0.2);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(where(end)) < 600, 1000);
        wheel(Qt::ScrollBegin, 0);
        const double at = where(end);
        wheel(Qt::ScrollUpdate, -dir * 10); // the post moves 2x the fingers
        QCOMPARE(m_host->property("moved").toInt(), end);
        QCOMPARE(where(end), at - dir * 20);
        wheel(Qt::ScrollUpdate, -dir * 10);
        QCOMPARE(where(end), at - dir * 40);
        // Pushed past its place: it gives way there, never beyond the post it left.
        for (int i = 0; i < 60; ++i)
            wheel(Qt::ScrollUpdate, -dir * 40);
        QVERIFY(dir * where(end) < 0);
        QVERIFY(qAbs(where(end)) < 0.5 * m_host->property("span").toDouble());
        wheel(Qt::ScrollEnd, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_host->property("slideX").toDouble() == 0
                                     && !m_host->property("sliding").toBool(), 3000);
        QCOMPARE(m_host->property("moved").toInt(), end);
    }
    void catchOnTheWayToTheEnd_data()
    {
        QTest::addColumn<int>("dir");
        QTest::newRow("last post") << 1;
        QTest::newRow("first post") << -1;
    }

    // Two quick swipes: the second starts while the first still slides, and both count.
    void quickSwipesAllCount()
    {
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        // By hand, frame by frame and with the times of the events given: by the clock, the slide has
        // landed or the swipe is no flick any more on a slow machine.
        QObject *slide = nullptr;
        QObject *tracker = nullptr;
        letGo(-450, 1, -0.2);
        for (QObject *o : m_host->findChildren<QObject *>()) {
            if (o->inherits("SpringValue") && o->property("running").toBool()
                && o->property("value").toDouble() == -450)
                slide = o;
            else if (o->inherits("SwipeTracker"))
                tracker = o;
        }
        QVERIFY(slide && tracker);
        for (int i = 0; i < 60 && where(3) >= 600; ++i)
            QMetaObject::invokeMethod(slide, "advance", Q_ARG(double, 0.016));
        QVERIFY(where(3) < 600);
        double time = double(QDateTime::currentMSecsSinceEpoch());
        const auto fingers = [&](Qt::ScrollPhase phase, double dx) {
            QMetaObject::invokeMethod(tracker, "feed", Q_ARG(int, int(phase)), Q_ARG(double, dx),
                                      Q_ARG(double, 0.0), Q_ARG(bool, true), Q_ARG(double, time));
            time += 10;
        };
        fingers(Qt::ScrollBegin, 0);
        fingers(Qt::ScrollUpdate, -40);
        fingers(Qt::ScrollUpdate, -40);
        const double at = where(3);
        QVERIFY(at > 0); // the first post is still on screen, left of the second
        fingers(Qt::ScrollEnd, 0);
        QCOMPARE(where(3), at);
        QCOMPARE(previewed("swipePrevious"), QStringLiteral("g2"));
        QTRY_COMPARE_WITH_TIMEOUT(m_host->property("moved").toInt(), 4, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_host->property("sliding").toBool(), 1000);
        QCOMPARE(m_host->property("slideX").toDouble(), 0.0);
    }

    // G74: a key pressed while the fingers swipe (on the way to a shortcut, say) does not keep the
    // post from landing or springing back once they lift.
    void swipeEndsWithAKeyDown_data()
    {
        QTest::addColumn<Qt::KeyboardModifiers>("held");
        QTest::newRow("no key") << Qt::KeyboardModifiers(Qt::NoModifier);
        QTest::newRow("Shift") << Qt::KeyboardModifiers(Qt::ShiftModifier);
        QTest::newRow("Cmd or Ctrl") << Qt::KeyboardModifiers(Qt::ControlModifier);
    }
    void swipeEndsWithAKeyDown()
    {
        QFETCH(Qt::KeyboardModifiers, held);
        QTRY_VERIFY_WITH_TIMEOUT(phase().isEmpty() && t() == 1.0, 3000);
        const double fit = m_host->property("scale").toDouble();
        const auto send = [&](Qt::ScrollPhase phase, int dx, Qt::KeyboardModifiers modifiers, int dy = 0) {
            const QPointF at(600, 400);
            QWheelEvent event(at, m_window->mapToGlobal(at), QPoint(dx, dy), QPoint(dx * 2, dy * 2),
                              Qt::NoButton, modifiers, phase, true);
            QCoreApplication::sendEvent(m_window.get(), &event);
        };
        send(Qt::ScrollBegin, 0, Qt::NoModifier);
        for (int i = 0; i < 5; ++i) {
            QTest::qWait(10);
            send(Qt::ScrollUpdate, -20, Qt::NoModifier);
        }
        QVERIFY(m_host->property("slideX").toDouble() < -50);
        send(Qt::ScrollEnd, 0, held);
        // The momentum of the flick, a little downwards too and going on after the next post has
        // landed, is no zoom.
        send(Qt::ScrollBegin, 0, held);
        for (int i = 0; i < 60; ++i) {
            QTest::qWait(10);
            send(Qt::ScrollMomentum, -15, held, 12);
        }
        send(Qt::ScrollEnd, 0, held);
        QTRY_COMPARE_WITH_TIMEOUT(m_host->property("slideX").toDouble(), 0.0, 3000);
        QTRY_VERIFY(!m_host->property("zoomMoving").toBool());
        QCOMPARE(m_host->property("scale").toDouble(), fit);
        // A scroll with Cmd/Ctrl held from the start still zooms, its momentum too.
        if (held != Qt::ControlModifier)
            return;
        send(Qt::ScrollBegin, 0, held);
        send(Qt::ScrollUpdate, 0, held, 12);
        QTRY_VERIFY(!m_host->property("zoomMoving").toBool());
        const double scrolled = m_host->property("scale").toDouble();
        QVERIFY(scrolled > fit);
        send(Qt::ScrollMomentum, 0, held, 12);
        QTRY_VERIFY(m_host->property("scale").toDouble() > scrolled);
    }

    // A viewer shows only the post it was opened on: not the first post or the one viewed
    // before, which the host hands over on the way (their media would load, and a video of them
    // would start playing).
    void opensOnlyTheWantedPost()
    {
        QMetaObject::invokeMethod(m_host, "openHosted", Q_ARG(QVariant, 1), Q_ARG(QVariant, 3));
        QTRY_VERIFY(!m_host->property("hostedShown").toStringList().isEmpty());
        QTest::qWait(50);
        QCOMPARE(m_host->property("hostedShown").toStringList(), QStringList{QStringLiteral("g3")});
    }
};

QTEST_MAIN(TstViewerFlight)
#include "tst_viewerflight.moc"
