// The viewer in the compact (phone) layout, touched with a finger: swipes, taps, the icon bar and
// the details sheet (docs/superpowers/specs/2026-12-22-phone-screens-design.md). Real Viewer.qml,
// offscreen, over synthetic posts (no media, no network).

#include "phonescene.h"
#include "backend/jobs/originalstore.h"
#include "springvalue.h"
#include "viewerlogic.h"

#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QSignalSpy>

#include <QQmlExtensionPlugin>
#include <QQmlProperty>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using namespace phone;

namespace
{
/// Seven posts: 0 to 4 are stills, 5 is a video, 6 a still.
constexpr const char *kScene = R"(
    property alias viewer: viewer
    property var posts: []
    property int closed: 0
    readonly property real scale: viewer.stage.zoom.scale
    readonly property real imageLeft: viewer.stage.zoom.imageLeft
    readonly property int layers: Layers.depth
    function closeTop() { return Layers.closeTop(); }
    function arm() { Selection.setQuickTarget("phone", "a1", "Cats"); }
    function developer(on) { Prefs.developerMode = on; }
    function moreIds() { return viewer.moreItems().map(it => it.id); }
    Viewer {
        id: viewer
        anchors.fill: parent
        posts: window.posts
        index: 2
        source: "favorites"
        viewKey: "phone"
        onCloseRequested: window.closed += 1
    }
    function fill(items, blacklisted) {
        const out = [];
        for (let i = 0; i < 7; ++i)
            out.push({ id: items[i], remoteId: "" + (900 + i), width: 2000, height: 3000, tags: ["a_tag"],
                       mediaRef: "i:" + items[i], hasNotes: false, rating: "general", score: 10,
                       kind: i === 5 ? "video" : "image", mediaType: i === 5 ? "video/mp4" : "image/jpeg",
                       blacklisted: i === blacklisted, blacklistTag: "a_tag", md5: "0f" + i, postedAt: 1700000000 });
        posts = out;
    }
)";

/// Seven library items with a decodable original on disk, post 5 a real video if `clip`; returns
/// their ids.
QStringList storeImages(TestBackend &tb, bool clip)
{
    const QString data = tb.dir.path() + "/data/";
    const QString path = "originals/still.png";
    QDir(data).mkpath("originals");
    QImage image(200, 300, QImage::Format_RGB32);
    image.fill(QColor(90, 120, 160));
    if (!image.save(data + path))
        qFatal("cannot store the test image");
    const QString video = "originals/clip.mp4";
    if (!QFile::copy(QStringLiteral(VECTORS_DIR "/../fixtures/video/clip.mp4"), data + video))
        qFatal("cannot store the test video");
    QStringList items;
    for (int i = 0; i < 7; ++i)
        items << makeItem(tb, QString::number(900 + i), QString("still%1.jpg").arg(i));
    tb.backend->db().runBlocking([&](QSqlDatabase &db) {
        for (int i = 0; i < 7; ++i) {
            const bool isVideo = clip && i == 5;
            const QString file = isVideo ? video : path;
            panbooru::backend::OriginalStore::recordOriginal(db, items[i], "hash-" + items[i], file,
                                                             isVideo ? "video/mp4" : "image/png",
                                                             QFileInfo(data + file).size());
        }
    });
    return items;
}

class ViewerScene : public PhoneScene
{
public:
    explicit ViewerScene(int index = 2, QSize size = pixel, int blacklisted = -1,
                         bool clip = false)
        : PhoneScene((QByteArray(kScene) + kInsets)
                         .replace("index: 2", "index: " + QByteArray::number(index)),
                     size)
    {
        QMetaObject::invokeMethod(window(), "fill", Q_ARG(QVariant, storeImages(backend(), clip)),
                                  Q_ARG(QVariant, blacklisted));
        if (!QTest::qWaitFor([this] { return viewer()->property("chromeIn").toBool(); }))
            qFatal("the viewer did not open");
        settle();
    }
    /// Waits until the open still is decoded (a double-tap zooms only then).
    bool ready() const
    {
        return QTest::qWaitFor([this] {
            return viewer()->property("stage").value<QObject *>()->property("ready").toBool()
                && viewer()->property("morphPhase").toString().isEmpty();
        });
    }
    QQuickItem *viewer() const { return window()->property("viewer").value<QQuickItem *>(); }
    int index() const { return viewer()->property("index").toInt(); }
    qreal slideX() const { return viewer()->property("slideX").toReal(); }
    bool controls() const { return viewer()->property("controlsShown").toBool(); }
    void setControls(bool on) { QMetaObject::invokeMethod(viewer(), on ? "revealControls" : "hideControls"); }
    bool sheetOpen() const { return item("detailsSheet") != nullptr; }
    /// A tap, waited for past the double-tap interval.
    void singleTap(QPointF at)
    {
        tap(at);
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
    }
    void doubleTap(QPointF at)
    {
        tap(at);
        QTest::qWait(30);
        tap(at);
    }
    /// Two fingers, the first down a moment before the second, moved together. Both stay down.
    void pinch(QPoint from0, QPoint to0, QPoint from1, QPoint to1)
    {
        touch().press(0, from0, window());
        QTest::qWait(20);
        touch().stationary(0).press(1, from1, window());
        for (int i = 1; i <= 10; ++i) {
            QTest::qWait(15);
            touch().move(0, from0 + (to0 - from0) * i / 10, window())
                .move(1, from1 + (to1 - from1) * i / 10, window());
        }
        QTest::qWait(20);
    }
};
constexpr QPointF kMiddle{205, 460};

/// Looks at every frame of the window for the original of library item `id`, drawn as it is: larger
/// than the one pixel that keeps a neighbor's texture warm, and under no layer effect (a blur).
class SharpFrames
{
public:
    SharpFrames(QQuickWindow *window, const QString &id) : m_window(window), m_id(id)
    {
        m_frames = QObject::connect(window, &QQuickWindow::afterAnimating, window, [this] {
            ++m_count;
            if (drawn(m_window->contentItem()))
                m_seen = true;
        });
    }
    ~SharpFrames() { QObject::disconnect(m_frames); }
    bool seen() const { return m_seen; }
    void reset() { m_seen = false; }
    /// Waits for a frame that starts now.
    bool next()
    {
        const int before = m_count;
        m_window->update();
        return QTest::qWaitFor([&] { return m_count > before; });
    }

private:
    bool drawn(QQuickItem *item) const
    {
        if (!item->isVisible() || item->opacity() <= 0)
            return false;
        if (QQmlProperty(item, "layer.enabled", qmlContext(item)).read().toBool()
            && QQmlProperty(item, "layer.effect", qmlContext(item)).read().value<QObject *>())
            return false;
        if (item->inherits("QQuickImage") && item->width() > 1) {
            const QString source = item->property("source").toUrl().toString();
            constexpr int kReady = 1; // Image.Ready
            if (item->property("status").toInt() == kReady && source.contains(m_id)
                && !source.contains("recipe="))
                return true;
        }
        const QList<QQuickItem *> children = item->childItems();
        return std::any_of(children.cbegin(), children.cend(),
                           [this](QQuickItem *child) { return drawn(child); });
    }

    QQuickWindow *m_window;
    QString m_id;
    QMetaObject::Connection m_frames;
    int m_count = 0;
    bool m_seen = false;
};
} // namespace

class TstPhoneViewer : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase() { isolateSettings(m_settingsDir); }
    void init()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop|Unable to assign"));
    }

    void swipeLeftIsNext()
    {
        ViewerScene scene;
        scene.swipe({300, 460}, {80, 465});
        QTRY_COMPARE(scene.index(), 3);
        QTRY_COMPARE(scene.slideX(), 0.0);
        QVERIFY(!scene.viewer()->property("closing").toBool());
    }

    void swipeRightIsPrevious()
    {
        ViewerScene scene;
        scene.swipe({80, 460}, {300, 465});
        QTRY_COMPARE(scene.index(), 1);
    }

    void postFollowsTheFinger()
    {
        ViewerScene scene;
        scene.swipe({300, 460}, {200, 460}, 200, false);
        QVERIFY2(qAbs(scene.slideX() + 100) <= 12, qPrintable(QString::number(scene.slideX())));
        scene.release({200, 460});
    }

    void shortSwipeSpringsBack()
    {
        ViewerScene scene;
        scene.swipe({250, 460}, {210, 460}, 400);
        QTRY_COMPARE(scene.slideX(), 0.0);
        QCOMPARE(scene.index(), 2);
    }

    void lastPostGivesWay()
    {
        ViewerScene scene(6);
        scene.swipe({300, 460}, {100, 460}, 200, false);
        QVERIFY(scene.slideX() < -20);
        QVERIFY2(scene.slideX() > -100, qPrintable(QString::number(scene.slideX())));
        scene.release({100, 460});
        QTRY_COMPARE(scene.slideX(), 0.0);
        QCOMPARE(scene.index(), 6);
    }

    void blurredAndVideoSwipe()
    {
        {
            ViewerScene scene(2, PhoneScene::pixel, 2);
            QVERIFY(scene.viewer()->property("blurred").toBool());
            scene.swipe({300, 760}, {80, 760});
            QTRY_COMPARE(scene.index(), 3);
        }
        ViewerScene scene(5);
        scene.swipe({300, 460}, {80, 460});
        QTRY_COMPARE(scene.index(), 6);
    }

    // G77b: a video that starts loading again (it stalls, or is tried again) just before the slide
    // to the next post lands: the landing must not happen inside that change, or the stage takes the
    // picture it lands on for one that never finishes loading.
    void videoWaitsAsTheSwipeLands()
    {
        ViewerScene scene(5);
        auto *stage = scene.viewer()->property("stage").value<QObject *>();
        auto *surface = stage->property("videoSurface").value<QObject *>();
        QTRY_VERIFY(surface->property("resolved").toBool());
        // Not loading, whatever this machine's player makes of the file: its download failed.
        QMetaObject::invokeMethod(stage->property("player").value<QObject *>(), "unload");
        surface->setProperty("_loadFailed", true);
        QVERIFY(!stage->property("loading").toBool());

        scene.swipe({300, 460}, {80, 460}, 500); // slowly: the slide lasts more than a few frames
        SpringValue *slide = nullptr;
        for (SpringValue *spring : scene.viewer()->findChildren<SpringValue *>()) {
            if (spring->running())
                slide = spring;
        }
        QVERIFY(slide);
        QVERIFY(QSignalSpy(slide, &SpringValue::valueChanged).wait()); // its first frame
        // Up to where the next frame, however short, lands it (at 4 px). No event is processed, so
        // that frame stays due.
        QElapsedTimer sinceFrame;
        sinceFrame.start();
        while (qAbs(slide->target() - slide->value()) > 4.02)
            slide->advance(0.0001);
        while (sinceFrame.elapsed() < 2) { } // the frame clock counts whole milliseconds
        QCOMPARE(scene.index(), 5);
        surface->setProperty("_loadFailed", false); // as a retry does

        QTRY_COMPARE(scene.index(), 6);
        QTRY_VERIFY(stage->property("ready").toBool());
        QTRY_VERIFY(!stage->property("loading").toBool());
        QVERIFY(!scene.viewer()->property("showSpinner").toBool());
    }

    void swipeDownCloses()
    {
        ViewerScene scene;
        scene.swipe(kMiddle, kMiddle + QPointF(10, 200));
        QVERIFY(scene.viewer()->property("closing").toBool());
        QTRY_COMPARE(scene.window()->property("closed").toInt(), 1);
        QCOMPARE(scene.index(), 2);
    }

    void zoomedDragPans()
    {
        ViewerScene scene;
        QVERIFY(scene.ready());
        const qreal fit = scene.window()->property("scale").toReal();
        scene.doubleTap(kMiddle);
        QTRY_VERIFY(scene.window()->property("scale").toReal() > fit * 1.5);
        QTest::qWait(600); // the zoom's spring
        const qreal left = scene.window()->property("imageLeft").toReal();
        scene.swipe({300, 460}, {200, 460});
        QCOMPARE(scene.index(), 2);
        QCOMPARE(scene.slideX(), 0.0);
        QVERIFY(scene.window()->property("imageLeft").toReal() < left - 50);
    }

    void secondFingerDropsTheSwipe()
    {
        ViewerScene scene;
        QVERIFY(scene.ready());
        const qreal fit = scene.window()->property("scale").toReal();
        scene.swipe({260, 460}, {200, 460}, 150, false);
        QVERIFY(scene.slideX() < -30);
        scene.touch().stationary(0).press(1, QPoint(300, 500), scene.window());
        for (int i = 1; i <= 10; ++i) {
            QTest::qWait(15);
            scene.touch().move(0, QPoint(200 - 12 * i, 460 - 12 * i), scene.window())
                .move(1, QPoint(300 + 8 * i, 500 + 12 * i), scene.window());
        }
        scene.touch().release(0, QPoint(80, 340), scene.window()).release(1, QPoint(380, 620), scene.window());
        QTest::qWait(500);
        QCOMPARE(scene.index(), 2);
        QCOMPARE(scene.slideX(), 0.0);
        QVERIFY(!scene.viewer()->property("closing").toBool());
        const qreal scale = scene.window()->property("scale").toReal();
        QVERIFY2(scale > fit * 1.2, qPrintable(QString("%1 from %2").arg(scale).arg(fit)));
    }

    void pinchZooms()
    {
        ViewerScene scene;
        QVERIFY(scene.ready());
        const qreal fit = scene.window()->property("scale").toReal();
        scene.touch().press(0, QPoint(200, 460), scene.window()).press(1, QPoint(260, 500), scene.window());
        for (int i = 1; i <= 10; ++i) {
            QTest::qWait(15);
            scene.touch().move(0, QPoint(200 - 12 * i, 460 - 12 * i), scene.window())
                .move(1, QPoint(260 + 8 * i, 500 + 12 * i), scene.window());
        }
        scene.touch().release(0, QPoint(80, 340), scene.window()).release(1, QPoint(340, 620), scene.window());
        QVERIFY(scene.window()->property("scale").toReal() > fit * 1.2);
        QCOMPARE(scene.index(), 2);
        QCOMPARE(scene.slideX(), 0.0);
    }

    // G67: two fingers pinched together at the fit have nothing to zoom out to. They land and lift one
    // after the other, as fingers do, and that is no swipe: the viewer stays open on its post.
    void pinchInAtTheFitIsNoSwipe_data()
    {
        QTest::addColumn<QPoint>("last");
        QTest::newRow("low on the screen") << QPoint(150, 560);
        QTest::newRow("at the right") << QPoint(330, 200);
    }
    void pinchInAtTheFitIsNoSwipe()
    {
        QFETCH(QPoint, last);
        ViewerScene scene;
        QVERIFY(scene.ready());
        const qreal fit = scene.window()->property("scale").toReal();
        const QPoint other = last + QPoint(-40, 50);
        scene.pinch(last + QPoint(20, -50), last, other + QPoint(-20, 50), other);
        QCOMPARE(scene.window()->property("scale").toReal(), fit);
        QCOMPARE(scene.slideX(), 0.0);
        scene.touch().stationary(0).release(1, other, scene.window());
        QTest::qWait(20);
        scene.touch().move(0, last + QPoint(1, 1), scene.window());
        QTest::qWait(20);
        const qreal slid = scene.slideX();
        scene.touch().release(0, last + QPoint(1, 1), scene.window());
        QTest::qWait(500);
        QVERIFY(!scene.viewer()->property("closing").toBool());
        QCOMPARE(scene.window()->property("closed").toInt(), 0);
        QCOMPARE(scene.index(), 2);
        QVERIFY2(qAbs(slid) < 20, qPrintable(QString::number(slid)));
    }

    // G68: a zoomed picture pinched further stays where the fingers left it when they lift one after
    // the other: the last one pans by as much as it moves.
    void lastFingerOfAPinchPansByItsOwnWay()
    {
        ViewerScene scene;
        QVERIFY(scene.ready());
        const qreal fit = scene.window()->property("scale").toReal();
        const auto zoom = [&](const char *name) {
            return scene.viewer()->property("stage").value<QObject *>()->property("zoom")
                .value<QObject *>()->property(name);
        };
        scene.doubleTap(kMiddle);
        QTRY_VERIFY(scene.window()->property("scale").toReal() > fit * 1.5 && !zoom("moving").toBool());
        const qreal zoomed = scene.window()->property("scale").toReal();
        const QPoint last(150, 390), other(260, 530);
        scene.pinch({190, 440}, last, {220, 480}, other);
        QVERIFY(scene.window()->property("scale").toReal() > zoomed * 1.2);
        const auto place = [&] {
            return QPointF(zoom("imageLeft").toReal(), zoom("imageTop").toReal());
        };
        const QPointF before = place();
        scene.touch().stationary(0).release(1, other, scene.window());
        QTest::qWait(20);
        scene.touch().move(0, last + QPoint(2, 2), scene.window());
        QTest::qWait(20);
        const QPointF moved = place() - before;
        scene.touch().release(0, last + QPoint(2, 2), scene.window());
        QVERIFY2(qAbs(moved.x()) < 20 && qAbs(moved.y()) < 20,
                 qPrintable(QString("a move by 2, 2 panned by %1, %2").arg(moved.x()).arg(moved.y())));
    }

    // G72: an animation that could not be loaded says nothing about the next one.
    void oneFailedAnimationLeavesTheNextAlone()
    {
        ViewerScene scene(2, {1280, 900});
        QVERIFY(scene.ready());
        QVariantList posts = scene.window()->property("posts").toList();
        const auto animate = [&](int i, const QString &ref) {
            QVariantMap post = posts[i].toMap();
            post["mediaType"] = "image/gif";
            post["mediaRef"] = ref;
            posts[i] = post;
        };
        const QString good = posts[4].toMap()["id"].toString();
        const QByteArray gif = QByteArray::fromBase64(
            "R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7");
        const QString file = "originals/anim.gif";
        {
            QFile out(scene.backend().dir.path() + "/data/" + file);
            QVERIFY(out.open(QIODevice::WriteOnly) && out.write(gif) == gif.size());
        }
        scene.backend().backend->db().runBlocking([&](QSqlDatabase &db) {
            panbooru::backend::OriginalStore::recordOriginal(db, good, "hash-gif", file, "image/gif",
                                                             gif.size());
        });
        QVariantMap gone = posts[3].toMap();
        gone["id"] = "gone";
        posts[3] = gone;
        animate(3, "i:gone");
        animate(4, "i:" + good);
        scene.window()->setProperty("posts", posts);

        QObject *stage = scene.viewer()->property("stage").value<QObject *>();
        const auto retryShown = [&] {
            bool shown = false;
            walk(scene.viewer(), [&](QQuickItem *item) {
                shown = shown || item->property("iconName").toString() == "retry";
            });
            return shown;
        };
        QTest::keyClick(scene.window(), Qt::Key_Right);
        QTRY_COMPARE(scene.index(), 3);
        QTRY_VERIFY(retryShown());
        QTest::keyClick(scene.window(), Qt::Key_Right);
        QTRY_COMPARE(scene.index(), 4);
        QTRY_VERIFY(stage->property("ready").toBool()); // it plays
        QVERIFY(!retryShown());
    }

    // G73: a blacklisted video stays still until it is shown (autoplay waits for Show too).
    void spaceDoesNotPlayABlurredVideo()
    {
        ViewerScene scene(5, {1280, 900}, 5, true);
        QObject *viewer = scene.viewer();
        QObject *surface = viewer->property("stage").value<QObject *>()
                               ->property("videoSurface").value<QObject *>();
        QTRY_VERIFY(surface->property("resolved").toBool()); // its file is open
        QVERIFY(viewer->property("blurred").toBool());
        QVERIFY(!surface->property("playing").toBool());
        QTest::keyClick(scene.window(), Qt::Key_Space);
        QVERIFY(!(viewer->property("blurred").toBool() && surface->property("playing").toBool()));
    }

    // G127: a blacklisted post is drawn blurred until Show (docs/features/tag-blacklist.md), so the
    // step away from it does not show it either, however long the next post takes.
    void steppingFromABlurredPostKeepsItBlurred()
    {
        ViewerScene scene(4, {1280, 900}, 4);
        QVERIFY(scene.ready());
        // The next one is a video the viewer can't play: nothing ever covers what is left over.
        QVariantList posts = scene.window()->property("posts").toList();
        QVariantMap video = posts[5].toMap();
        video["mediaType"] = "video/webm";
        posts[5] = video;
        scene.window()->setProperty("posts", posts);
        QObject *viewer = scene.viewer();
        const QString id = viewer->property("current").toMap().value("id").toString();
        SharpFrames sharp(scene.window(), id);
        viewer->setProperty("shownId", id); // Show: the watch sees the picture
        QTRY_VERIFY(sharp.seen());
        viewer->setProperty("shownId", "");
        QVERIFY(viewer->property("blurred").toBool());
        sharp.reset();
        QVERIFY(sharp.next());
        QVERIFY(!sharp.seen());

        QTest::keyClick(scene.window(), Qt::Key_Right);
        QTRY_COMPARE(scene.index(), 5);
        QObject *stage = viewer->property("stage").value<QObject *>();
        QVERIFY(stage->property("unsupported").toBool());
        QVERIFY(sharp.next());
        QVERIFY2(!sharp.seen(), "the blurred post was drawn sharp after the step");
    }

    // G128: nor does its leave animation when it is removed.
    void removingABlurredPostKeepsItBlurred()
    {
        ViewerScene scene(2, {1280, 900}, 2);
        QVERIFY(scene.ready());
        QObject *viewer = scene.viewer();
        const QString id = viewer->property("current").toMap().value("id").toString();
        SharpFrames sharp(scene.window(), id);
        viewer->setProperty("shownId", id); // Show: the watch sees the picture
        QTRY_VERIFY(sharp.seen());
        viewer->setProperty("shownId", "");
        QVERIFY(viewer->property("blurred").toBool());
        sharp.reset();
        QVERIFY(sharp.next());
        QVERIFY(!sharp.seen());

        QMetaObject::invokeMethod(viewer, "removeCurrent");
        QTRY_COMPARE(scene.index(), 3);
        // Longer than the animation (480 ms).
        QVERIFY2(!QTest::qWaitFor([&] { return sharp.seen(); }, 800),
                 "the blurred post was drawn sharp while it left");
    }

    void tapTogglesControls()
    {
        for (int index : {2, 5}) { // a still and a video
            ViewerScene scene(index);
            scene.setControls(false);
            scene.singleTap(kMiddle);
            QVERIFY(scene.controls());
            scene.singleTap(kMiddle);
            QVERIFY(!scene.controls());
        }
    }

    void doubleTapLeavesControls()
    {
        ViewerScene scene;
        QVERIFY(scene.ready());
        scene.setControls(false);
        scene.doubleTap(kMiddle);
        QTest::qWait(600);
        QVERIFY(!scene.controls());
    }

    void controlsStayUp()
    {
        ViewerScene scene;
        scene.setControls(false);
        scene.singleTap(kMiddle);
        QTest::qWait(2600);
        QVERIFY(scene.controls());
        // A swipe leaves them as they are.
        scene.swipe({300, 460}, {80, 460});
        QTRY_COMPARE(scene.index(), 3);
        QVERIFY(scene.controls());
    }

    /// The pointer position Qt makes up for a touch on a button is no mouse movement.
    void buttonTapKeepsControls()
    {
        ViewerScene scene;
        scene.setControls(false);
        scene.singleTap(kMiddle);
        QVERIFY(scene.controls());
        QTRY_VERIFY(scene.item("viewerDetails"));
        scene.tap(scene.item("viewerDetails"));
        QTRY_VERIFY(scene.sheetOpen());
        QTest::qWait(2600);
        QVERIFY(scene.controls());
    }

    /// Controls that stay over a picture still leave a video that starts to play.
    void controlsLeavePlayingVideo()
    {
        ViewerScene scene(4, PhoneScene::pixel, -1, true);
        scene.setControls(false);
        scene.singleTap(kMiddle);
        QTest::qWait(2600);
        QVERIFY(scene.controls());
        scene.swipe({300, 460}, {80, 460});
        QTRY_COMPARE(scene.index(), 5);
        QObject *surface = scene.viewer()->property("stage").value<QObject *>()
                               ->property("videoSurface").value<QObject *>();
        QTRY_VERIFY(surface->property("playing").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!scene.controls(), 4000);
    }

    void noteTapKeepsControls()
    {
        ViewerScene scene;
        scene.viewer()->setProperty("notes", QVariantList{QVariantMap{
            {"id", "1"}, {"x", 800}, {"y", 1300}, {"width", 400}, {"height", 400}, {"body", "A note"}}});
        QVERIFY(scene.ready());
        QQuickItem *layer = scene.item("notesLayer");
        QVERIFY(layer);
        scene.setControls(false);
        scene.singleTap(kMiddle);
        QCOMPARE(layer->property("pinnedIndex").toInt(), 0);
        QVERIFY(!scene.controls());
    }

    void barFits()
    {
        for (int width : {411, 360}) {
            ViewerScene scene(2, {width, 918});
            QQuickItem *bar = scene.item("viewerBar");
            QQuickItem *back = scene.item("viewerBack");
            QVERIFY(bar && back);
            QCOMPARE(outside(scene.window()->contentItem()), QString());
            QCOMPARE(smallTargets(scene.window()->contentItem()), QString());
            const QRectF barRect = bar->mapRectToScene(bar->boundingRect());
            const QRectF backRect = back->mapRectToScene(back->boundingRect());
            QVERIFY2(!barRect.intersects(backRect), qPrintable(describe(bar)));
            QVERIFY2(barRect.right() <= width && barRect.left() >= 0, qPrintable(describe(bar)));
            QVERIFY(backRect.width() >= 48 && backRect.height() >= 48);
            int buttons = 0;
            walk(bar, [&](QQuickItem *item) {
                if (item->property("iconName").isNull())
                    return;
                ++buttons;
                QVERIFY2(item->width() >= 48 && item->height() >= 48, qPrintable(describe(item)));
            });
            QCOMPARE(buttons, 5);
            scene.shot("viewer");
        }
    }

    void moreMenuItems()
    {
        ViewerScene scene;
        const auto ids = [&] {
            QVariant out;
            QMetaObject::invokeMethod(scene.window(), "moreIds", Q_RETURN_ARG(QVariant, out));
            return out.toStringList();
        };
        scene.viewer()->setProperty("source", "gelbooru");
        QCOMPARE(ids(), QStringList({"external", "edit", "link", "fullscreen"}));
        scene.viewer()->setProperty("source", "favorites");
        QMetaObject::invokeMethod(scene.window(), "arm");
        QMetaObject::invokeMethod(scene.window(), "developer", Q_ARG(QVariant, true));
        scene.viewer()->setProperty("notes", QVariantList{QVariantMap{
            {"id", "1"}, {"x", 10}, {"y", 10}, {"width", 40}, {"height", 40}, {"body", "A note"}}});
        const QStringList all = ids();
        QMetaObject::invokeMethod(scene.window(), "developer", Q_ARG(QVariant, false));
        QCOMPARE(all, QStringList({"picker", "external", "edit", "link", "md5", "notes", "fullscreen",
                                   "remove"}));
    }

    void moreMenuActs()
    {
        ViewerScene scene;
        scene.tap(scene.item("viewerMore"));
        QTRY_VERIFY(scene.item("menuEntry"));
        QTest::qWait(300);
        QCOMPARE(outside(scene.window()->contentItem()), QString());
        scene.shot("viewer-more");
        QQuickItem *copy = nullptr;
        walk(scene.window()->contentItem(), [&](QQuickItem *item) {
            if (item->objectName() == "menuLabel" && item->property("text").toString() == "Copy booru link")
                copy = item;
        });
        QVERIFY(copy);
        QGuiApplication::clipboard()->clear();
        scene.tap(copy);
        QTRY_VERIFY(QGuiApplication::clipboard()->text().contains("902"));
        QTRY_VERIFY(!scene.item("menuEntry"));
    }

    void detailsOpenAsSheet()
    {
        ViewerScene scene;
        scene.tap(scene.item("viewerDetails"));
        QTRY_VERIFY(scene.sheetOpen());
        QTRY_VERIFY(scene.viewer()->property("panelOpen").toBool());
        QTest::qWait(300);
        QVERIFY(scene.viewer()->property("panelOpen").toBool());
        QCOMPARE(scene.viewer()->property("reserved").toReal(), 0.0);
        QVERIFY(scene.item("tagRow"));
        QCOMPARE(outside(scene.window()->contentItem()), QString());
        walk(scene.window()->contentItem(), [&](QQuickItem *item) {
            if (item->objectName() == "tagRow" || item->objectName() == "postLink")
                QVERIFY2(item->height() >= 48, qPrintable(describe(item)));
        });
        scene.shot("viewer-details");
        QMetaObject::invokeMethod(scene.window(), "closeTop");
        QTRY_VERIFY(!scene.sheetOpen());
        QVERIFY(!scene.viewer()->property("panelOpen").toBool());
        QCOMPARE(scene.window()->property("closed").toInt(), 0);
    }

    void wideningSwapsSheetForPanel()
    {
        ViewerScene scene;
        scene.tap(scene.item("viewerDetails"));
        QTRY_VERIFY(scene.sheetOpen());
        QTest::qWait(300);
        scene.resize({1280, 900});
        QTRY_VERIFY(!scene.sheetOpen());
        QVERIFY(scene.viewer()->property("panelOpen").toBool());
        QTRY_COMPARE(scene.viewer()->property("reserved").toReal(),
                     scene.viewer()->property("panelWidth").toReal());
        QMetaObject::invokeMethod(scene.window(), "closeTop");
        QTRY_COMPARE(scene.window()->property("closed").toInt(), 1);
    }

    void tagHoldOpensMenu()
    {
        ViewerScene scene;
        scene.tap(scene.item("viewerDetails"));
        QTRY_VERIFY(scene.item("tagRow"));
        QTest::qWait(300);
        scene.hold(scene.item("tagRow"));
        QTRY_VERIFY(scene.item("menuLabel"));
        QStringList labels;
        walk(scene.window()->contentItem(), [&](QQuickItem *item) {
            if (item->objectName() == "menuLabel")
                labels << item->property("text").toString();
        });
        QCOMPARE(labels, QStringList({"Search", "Append to search", "Open in background"}));
    }

    void videoBarFits()
    {
        for (int width : {411, 360}) {
            ViewerScene scene(5, {width, 918});
            QQuickItem *bar = scene.item("videoBar");
            QVERIFY(bar);
            QCOMPARE(bar->width(), qreal(width - 24));
            QCOMPARE(outside(bar), QString());
            QCOMPARE(smallTargets(bar), QString());
            int sliders = 0;
            walk(bar, [&](QQuickItem *item) {
                if (!item->inherits("QQuickSlider"))
                    return;
                ++sliders;
                QVERIFY2(item->width() >= 100, qPrintable(describe(item)));
            });
            QCOMPARE(sliders, 1); // the timeline; mute stays, the volume slider goes
            scene.shot("viewer-video");
        }
    }

    void insetsAreClear()
    {
        for (int index : {2, 5}) {
            ViewerScene scene(index);
            const QStringList bars{"viewerBar", "viewerBack", "videoBar"};
            QVERIFY(!underInsets(scene.window()->contentItem(), bars).isEmpty());
            QMetaObject::invokeMethod(scene.window(), "inset");
            PhoneScene::settle();
            QCOMPARE(underInsets(scene.window()->contentItem(), bars), QString());
            scene.tap(scene.item("viewerDetails"));
            QTRY_VERIFY(scene.sheetOpen());
            QTest::qWait(300);
            QCOMPARE(underInsets(scene.window()->contentItem(), {"tagRow", "postLink"}), QString());
        }
    }

    void desktopTouchUnchanged()
    {
        ViewerScene scene(2, {1280, 900});
        scene.singleTap({640, 450});
        QVERIFY(scene.controls());
        scene.singleTap({640, 450});
        QVERIFY(scene.controls()); // no toggling: a touch shows them, as before
        scene.swipe({800, 450}, {400, 450});
        QTest::qWait(400);
        QCOMPARE(scene.index(), 2);
        QCOMPARE(scene.slideX(), 0.0);
    }

    // G104: after a removal the viewer moves on as stepping does: past blurred posts
    // (docs/features/tag-blacklist.md, "Viewer").
    void removalSkipsBlurredPosts()
    {
        ViewerScene scene(2, {1280, 900}, 3);
        const QVariantList posts = scene.window()->property("posts").toList();
        const auto current = [&] {
            return scene.viewer()->property("current").toMap().value("id").toString();
        };
        QCOMPARE(current(), posts[2].toMap().value("id").toString());
        QTRY_VERIFY(scene.viewer()->property("morphPhase").toString().isEmpty());
        QSignalSpy removed(scene.viewer(), SIGNAL(removed(QString)));
        QMetaObject::invokeMethod(scene.viewer(), "removeCurrent");
        QTRY_COMPARE(removed.count(), 1);
        QTRY_VERIFY(!scene.viewer()->property("removing").toBool());
        QVERIFY(!scene.viewer()->property("blurred").toBool());
        QCOMPARE(current(), posts[4].toMap().value("id").toString());
    }

    // G106: the icon bar does not name Gelbooru for a post of another booru.
    void barNamesNoOtherBooru()
    {
        ViewerScene scene(2, {1280, 900});
        QVariantList posts = scene.window()->property("posts").toList();
        for (QVariant &entry : posts) {
            QVariantMap post = entry.toMap();
            post.insert("remoteId", "rule34.xxx:" + post.value("remoteId").toString());
            entry = post;
        }
        scene.window()->setProperty("posts", posts);
        QTRY_VERIFY(scene.viewer()->property("morphPhase").toString().isEmpty());
        QMetaObject::invokeMethod(scene.viewer(), "move", Q_ARG(QVariant, 1), Q_ARG(QVariant, false));
        QTRY_COMPARE(scene.viewer()->property("current").toMap().value("remoteId").toString(),
                     "rule34.xxx:903");
        scene.setControls(true);
        QTRY_VERIFY(scene.item("viewerBar"));
        QStringList labels;
        walk(scene.item("viewerBar"), [&](QQuickItem *item) {
            if (const QVariant label = item->property("label"); label.isValid())
                labels << label.toString();
        });
        QVERIFY(labels.contains("Download original"));
        QCOMPARE(labels.filter("Gelbooru"), QStringList());
    }
};

QTEST_MAIN(TstPhoneViewer)
#include "tst_phoneviewer.moc"
