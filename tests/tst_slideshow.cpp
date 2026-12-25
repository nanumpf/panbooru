// The slideshow in the real viewer (docs/features/slideshow.md): which post follows, what pauses
// and stops it, its bar, and where it starts from. Offscreen, over synthetic posts, on a clock
// the test moves by hand. How long a post stays is tst_slideshowcontroller's.

#include "phonescene.h"
#include "slideshowcontroller.h"
#include "viewerlogic.h"

#include <QQmlExtensionPlugin>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using namespace phone;

namespace
{
constexpr const char *kScene = R"(
    property alias viewer: viewer
    property var posts: []
    property int closed: 0
    property int asked: 0
    property bool more: false
    property int start: 0
    property string source: "favorites"
    property string viewKey: "show"
    readonly property int toasts: Toasts.count
    function closeTop() { return Layers.closeTop(); }
    function safe(on) { Workspace.createWorkspace("Safe", on); }
    function interval() { return Prefs.slideshowInterval; }
    function setPrefs(seconds, toEnd) { Prefs.slideshowInterval = seconds; Prefs.slideshowVideosToEnd = toEnd; }
    Viewer {
        id: viewer
        anchors.fill: parent
        posts: window.posts
        index: window.start
        source: window.source
        viewKey: window.viewKey
        moreComing: window.more
        onCloseRequested: window.closed += 1
        onKeepLoadingRequested: window.asked += 1
        onRemoved: id => window.posts = window.posts.filter(p => p.id !== id)
    }
    // One letter a post: s still, v video, b and w the same blurred, x a still that is gone,
    // u a video of a kind that can't be played, g an animation (ShowScene::animate).
    function make(items, kinds) {
        return kinds.split("").map((c, i) => ({
            id: c === "x" ? "gone" + i : items[i], remoteId: "" + (900 + i), width: 2000, height: 3000,
            tags: ["a_tag"], mediaRef: c === "x" ? "i:gone" + i : "i:" + items[i], hasNotes: false,
            rating: "general", score: 10, kind: "vwu".includes(c) ? "video" : "image",
            mediaType: c === "g" ? "image/gif" : c === "u" ? "video/x-flv" : "vw".includes(c) ? "video/mp4" : "image/jpeg",
            blacklisted: "bw".includes(c), blacklistTag: "a_tag", postedAt: 1700000000 }));
    }
    function fill(items, kinds) { posts = make(items, kinds); }
    function add(items, kinds) { posts = posts.concat(make(items, kinds).slice(posts.length)); }
)";
constexpr QSize kDesktop{1280, 900};

/// The app's shell on its library of twelve favorites, or on Explore with posts from a Gelbooru
/// of the test's own.
class AppScene : public PhoneScene
{
public:
    explicit AppScene(const QString &page, QSize size = kDesktop)
        : PhoneScene(R"(
    readonly property bool ready: Workspace.phase === "ready"
    function start(page) { Router.reset(page); Workspace.createWorkspace("Show", false); }
    function select(key, ids, all) { for (const id of ids) Selection.galleryTouch(key, id, all, true); }
    function closeTop() { return Layers.closeTop(); }
    AppShell { anchors.fill: parent }
    Toaster {}
)",
                     size)
    {
        qobject_cast<panbooru::backend::GelbooruFetcher *>(backend().backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(m_gelbooru.baseUrl()));
        storeImages(backend(), false, 12);
        QMetaObject::invokeMethod(window(), "start", Q_ARG(QVariant, page));
        if (!QTest::qWaitFor([this] {
                return window()->property("ready").toBool() && gallery()
                    && gallery()->property("posts").toList().size() > 5;
            }))
            qFatal("no gallery");
        QTest::qWait(300);
    }
    /// The shown item of a QML type of the module, or null.
    QQuickItem *shown(const QByteArray &type) const
    {
        QQuickItem *hit = nullptr;
        walk(top(), [&](QQuickItem *item) {
            if (QByteArray(item->metaObject()->className()).startsWith(type + "_QMLTYPE"))
                hit = item;
        });
        return hit;
    }
    QQuickItem *gallery() const { return shown("Gallery"); }
    QQuickItem *viewer() const { return shown("Viewer"); }
    QString id(int index) const
    {
        return gallery()->property("posts").toList().value(index).toMap().value("id").toString();
    }
    QQuickItem *tile(int index) const
    {
        QVariant out;
        QMetaObject::invokeMethod(gallery(), "tileItem", Q_RETURN_ARG(QVariant, out),
                                  Q_ARG(QVariant, id(index)));
        return out.value<QQuickItem *>();
    }
    void select(const QList<int> &indices)
    {
        QStringList ids, all;
        for (int i : indices)
            ids << id(i);
        for (const QVariant &post : gallery()->property("posts").toList())
            all << post.toMap().value("id").toString();
        QMetaObject::invokeMethod(window(), "select", Q_ARG(QVariant, gallery()->property("selectionKey")),
                                  Q_ARG(QVariant, ids), Q_ARG(QVariant, all));
        QTest::qWait(300);
    }
    QQuickItem *menuEntry(const QString &label) const
    {
        QQuickItem *hit = nullptr;
        walk(top(), [&](QQuickItem *item) {
            if (item->objectName() == "menuLabel" && item->property("text").toString() == label)
                hit = item;
        });
        return hit;
    }
    /// A slideshow runs in the viewer, which was opened on post `index`.
    bool playsFrom(int index)
    {
        const QString expected = id(index);
        return QTest::qWaitFor([&] {
            return viewer() && viewer()->property("slideshow").value<QObject *>()->property("active").toBool()
                && viewer()->property("current").toMap().value("id").toString() == expected;
        });
    }

private:
    QQuickItem *top() const
    {
        QQuickItem *item = window()->contentItem();
        return item->parentItem() ? item->parentItem() : item;
    }
    static FakeResponse answer(const FakeRequest &request)
    {
        if (!request.target.contains("s=post"))
            return FakeResponse::json(200, "[]");
        QJsonArray posts;
        for (int id = 200; id > (request.target.contains("pid=0") || !request.target.contains("pid=") ? 180 : 200); --id) {
            const QString md5 = QString("%1").arg(id, 32, 16, QLatin1Char('0'));
            const QString url = "https://gelbooru.com/images/" + md5 + ".jpg";
            posts << QJsonObject{{"id", id}, {"created_at", "Sat Nov 28 04:01:06 -0600 2026"}, {"score", 1},
                                 {"width", 800}, {"height", 600}, {"md5", md5}, {"directory", "0a/1b"},
                                 {"image", md5 + ".jpg"}, {"rating", "general"}, {"source", ""},
                                 {"owner", "a"}, {"creator_id", 1}, {"parent_id", 0}, {"sample", 0},
                                 {"preview_height", 140}, {"preview_width", 250}, {"tags", "cat"},
                                 {"has_notes", "false"}, {"file_url", url}, {"preview_url", url},
                                 {"sample_url", url}, {"status", "active"}};
        }
        return FakeResponse::json(200, QJsonDocument(QJsonObject{
            {"@attributes", QJsonObject{{"limit", 20}, {"offset", 0}, {"count", 20}}},
            {"post", posts}}).toJson());
    }
    FakeHttpServer m_gelbooru{&AppScene::answer};
};

class ShowScene : public PhoneScene
{
public:
    /// The slideshow is not started yet.
    explicit ShowScene(const QString &kinds, const QByteArray &source = "favorites", int start = 0,
                       QSize size = kDesktop)
        : PhoneScene((QByteArray(kScene) + kInsets)
                         .replace("source: \"favorites\"", "source: \"" + source + "\"")
                         .replace("start: 0", "start: " + QByteArray::number(start)),
                     size)
    {
        m_items = storeImages(backend(), true, 12);
        call("setPrefs", 5, true);
        call("fill", m_items, kinds);
        if (!QTest::qWaitFor([this] {
                return viewer()->property("chromeIn").toBool()
                    && viewer()->property("morphPhase").toString().isEmpty();
            }))
            qFatal("the viewer did not open");
        settle();
        controller()->setManualClock(true);
        controller()->setDisplayWake({});
    }

    template <typename... Args> QVariant call(const char *function, const Args &...args)
    {
        QVariant out;
        if (!QMetaObject::invokeMethod(window(), function, Q_RETURN_ARG(QVariant, out),
                                       Q_ARG(QVariant, QVariant(args))...))
            qFatal("no function %s", function);
        return out;
    }
    void run(const char *function) { QMetaObject::invokeMethod(viewer(), function); }

    QQuickItem *viewer() const { return window()->property("viewer").value<QQuickItem *>(); }
    QObject *show() const { return viewer()->property("slideshow").value<QObject *>(); }
    SlideshowController *controller() const
    {
        return show()->property("controller").value<SlideshowController *>();
    }
    QObject *stage() const { return viewer()->property("stage").value<QObject *>(); }
    QObject *surface() const { return stage()->property("videoSurface").value<QObject *>(); }
    int index() const { return viewer()->property("index").toInt(); }
    QString position() const { return show()->property("position").toString(); }
    bool active() const { return controller()->active(); }
    bool running() const { return controller()->running(); }

    void start()
    {
        run("startSlideshow");
        settle();
    }
    /// The current post is on screen and the next one can follow.
    bool ready() const
    {
        return QTest::qWaitFor([this] {
            return controller()->property("shown").toBool()
                && controller()->property("next").toInt() == SlideshowController::NextReady;
        });
    }
    /// One interval, once everything is there.
    void interval()
    {
        QVERIFY(ready());
        controller()->advanceBy(5000);
        settle();
    }
    QStringList items() const { return m_items; }
    /// The posts of `kinds` again, with an animation of two frames, 0.4 s each, as post `index`.
    void animate(const QString &kinds, int index)
    {
        m_items[index] = makeItem(backend(), "950", "anim.gif");
        const QByteArray frame = QByteArray::fromHex("21f9040128000000" "2c000000000100010000" "0202");
        const QByteArray gif = QByteArray::fromHex("47494638396101000100800000000000ffffff"
                                                   "21ff0b4e45545343415045322e300301000000")
            + frame.chopped(1) + QByteArray::fromHex("014400") + frame + QByteArray::fromHex("4c01003b");
        const QString file = "originals/anim.gif";
        QFile out(backend().dir.path() + "/data/" + file);
        if (!out.open(QIODevice::WriteOnly) || out.write(gif) != gif.size())
            qFatal("cannot store the test animation");
        backend().backend->db().runBlocking([&](QSqlDatabase &db) {
            panbooru::backend::OriginalStore::recordOriginal(db, m_items[index], "hash-gif", file,
                                                             "image/gif", gif.size());
        });
        call("fill", m_items, kinds);
    }
    /// The posts of `kinds` again, with a file that no player can open as video `index`. (The other
    /// videos but the sixth are a PNG, which FFmpeg shows as a video of one picture.)
    void breakVideo(const QString &kinds, int index)
    {
        m_items[index] = makeItem(backend(), "951", "broken.mp4");
        const QByteArray bytes(4096, 'x');
        const QString file = "originals/broken.mp4";
        QFile out(backend().dir.path() + "/data/" + file);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size())
            qFatal("cannot store the broken video");
        backend().backend->db().runBlocking([&](QSqlDatabase &db) {
            panbooru::backend::OriginalStore::recordOriginal(db, m_items[index], "hash-broken", file,
                                                             "video/mp4", bytes.size());
        });
        call("fill", m_items, kinds);
    }

private:
    QStringList m_items;
};
} // namespace

class TstSlideshow : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase() { isolateSettings(m_settingsDir); }
    void init()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop|Unable to assign"));
    }

    // --- which post follows ---------------------------------------------------------------------
    void nextShown()
    {
        QQmlEngine engine;
        const ViewerLogic logic;
        const QJSValue posts = engine.evaluate(
            "[{id:'a'},{id:'b',blacklisted:true},{id:'c',blacklisted:true},{id:'d'},{id:'e',blacklisted:true}]");
        const QJSValue none = engine.evaluate("({})"), c = engine.evaluate("({c: true})");
        QCOMPARE(logic.nextShown(posts, 0, none, false), 3);
        QCOMPARE(logic.nextShown(posts, 0, c, false), 2);
        QCOMPARE(logic.nextShown(posts, 3, none, false), -1);
        QCOMPARE(logic.nextShown(posts, 3, none, true), 0);
        QCOMPARE(logic.nextShown(posts, -1, none, false), 0);
        const QJSValue one = engine.evaluate("[{id:'a'}]"), blurred = engine.evaluate("[{id:'a',blacklisted:true}]");
        QCOMPARE(logic.nextShown(one, 0, none, true), 0); // itself again
        QCOMPARE(logic.nextShown(one, 0, none, false), -1);
        QCOMPARE(logic.nextShown(blurred, 0, none, true), -1);
        QCOMPARE(logic.nextShown(engine.evaluate("[]"), 0, none, true), -1);
    }

    void collectionLoops()
    {
        ShowScene s("sss");
        s.start();
        QVERIFY(s.running());
        QCOMPARE(s.position(), QString("1 / 3"));
        for (int expected : {1, 2, 0, 1}) {
            s.interval();
            QCOMPARE(s.index(), expected);
        }
        QCOMPARE(s.position(), QString("2 / 3"));
        QVERIFY(s.running());
    }

    void exploreEndsOnTheLastPost()
    {
        ShowScene s("sss", "gelbooru", 1);
        s.start();
        s.interval();
        QCOMPARE(s.index(), 2);
        QTRY_VERIFY(s.controller()->property("shown").toBool());
        s.controller()->advanceBy(60000);
        QCOMPARE(s.index(), 2);
        QVERIFY(s.active() && s.controller()->ended());
        QCOMPARE(s.position(), QString("End"));
        // Play starts over.
        QTest::keyClick(s.window(), Qt::Key_Space);
        QCOMPARE(s.index(), 0);
        QVERIFY(s.running());
    }

    void exploreGoesOnWithMorePosts()
    {
        ShowScene s("sss", "gelbooru", 2);
        s.window()->setProperty("more", true);
        s.start();
        QCOMPARE(s.position(), QString("3")); // no invented total
        QTRY_VERIFY(s.controller()->property("shown").toBool());
        s.window()->setProperty("asked", 0);
        s.controller()->advanceBy(8000);
        QVERIFY(s.window()->property("asked").toInt() > 0);
        QCOMPARE(s.index(), 2);
        QVERIFY(s.running());
        s.call("add", s.items(), "sssss");
        QVERIFY(s.ready());
        s.controller()->advanceBy(50);
        QCOMPARE(s.index(), 3);
    }

    void aPostThatIsNotReadyIsSkipped()
    {
        ShowScene s("svs");
        s.breakVideo("svs", 1);
        s.start();
        s.interval();
        QCOMPARE(s.index(), 1);
        s.controller()->advanceBy(9000);
        QCOMPARE(s.index(), 1);
        QTRY_COMPARE(s.controller()->property("next").toInt(), int(SlideshowController::NextReady));
        s.controller()->advanceBy(1100);
        QCOMPARE(s.index(), 2);
    }

    void brokenPostsArePassedOver()
    {
        ShowScene s("sxus");
        s.start();
        for (int i = 0; i < 2; ++i) {
            QTRY_COMPARE(s.controller()->property("next").toInt(), int(SlideshowController::NextFailed));
            s.controller()->advanceBy(1000);
            PhoneScene::settle();
        }
        s.interval();
        QCOMPARE(s.index(), 3);
    }

    void stopsWhenEveryPostIsBroken()
    {
        ShowScene s("xxx");
        s.start();
        const int toasts = s.window()->property("toasts").toInt();
        for (int i = 0; i < 40 && s.active(); ++i) {
            s.controller()->advanceBy(5000);
            QTest::qWait(20);
        }
        QVERIFY(!s.active());
        QCOMPARE(s.window()->property("toasts").toInt(), toasts + 1);
        QCOMPARE(s.window()->property("closed").toInt(), 0);
    }

    // The next post is drawn in the same moment, also at the end of a long list that starts over.
    void theNextPostIsThereAtOnce()
    {
        ShowScene s("sssssvsssss", "favorites", 6); // the sixth is a real video
        // Too big to stay in the image cache unused, as real ones are.
        QImage big(2000, 3000, QImage::Format_RGB32);
        big.fill(Qt::darkCyan);
        QVERIFY(big.save(s.backend().dir.path() + "/data/originals/still.png"));
        s.start();
        for (int expected : {7, 8, 9, 10, 0, 1, 2}) {
            QVERIFY(s.ready());
            s.controller()->advanceBy(5000);
            QCOMPARE(s.index(), expected);
            QVERIFY(s.stage()->property("ready").toBool());
            PhoneScene::settle();
        }
    }

    void anAnimationPlaysOneLoop()
    {
        ShowScene s("sgs");
        s.animate("sgs", 1);
        s.start();
        s.interval(); // it was fetched ahead of time
        QCOMPARE(s.index(), 1);
        QVERIFY(s.stage()->property("animated").toBool());
        QTRY_VERIFY(s.controller()->property("shown").toBool());
        QVERIFY(s.controller()->property("loopProgress").toDouble() < 1);
        s.controller()->advanceBy(5000);
        QCOMPARE(s.index(), 1);
        QTRY_COMPARE(s.controller()->property("loopProgress").toDouble(), 1.0);
        QVERIFY(s.ready());
        s.controller()->advanceBy(50);
        QCOMPARE(s.index(), 2);
    }

    void aVideoThatEndsGoesOn()
    {
        ShowScene s("vss");
        s.start();
        QMetaObject::invokeMethod(s.surface(), "ended");
        QTRY_COMPARE(s.controller()->property("next").toInt(), int(SlideshowController::NextReady));
        s.controller()->advanceBy(50);
        QCOMPARE(s.index(), 1);

        ShowScene only("v");
        only.start();
        for (int i = 0; i < 2; ++i) {
            QMetaObject::invokeMethod(only.surface(), "ended");
            only.controller()->advanceBy(50);
            QCOMPARE(only.index(), 0);
            QVERIFY(only.running());
            QCOMPARE(only.controller()->progress(), 0.0);
        }
    }

    void theOnlyPostStays()
    {
        ShowScene s("s");
        s.start();
        for (int i = 0; i < 3; ++i) {
            s.interval();
            QCOMPARE(s.index(), 0);
            QVERIFY(s.running());
            QVERIFY(s.controller()->progress() < 0.1);
        }
    }

    // --- blacklist ------------------------------------------------------------------------------
    void blurredPostsAreNeverShown()
    {
        ShowScene s("sbws");
        s.start();
        for (int expected : {3, 0, 3}) {
            s.interval();
            QCOMPARE(s.index(), expected);
            QVERIFY(!s.viewer()->property("blurred").toBool());
        }
    }

    void startedOnABlurredPost()
    {
        ShowScene s("xb", "favorites", 1);
        QTRY_VERIFY(s.stage()->property("ready").toBool());
        QVERIFY(s.viewer()->property("blurred").toBool());
        s.start();
        QVERIFY(s.viewer()->property("blurred").toBool());
        // On to a post that shows nothing yet: the picture before it is not kept on screen sharp.
        QMetaObject::invokeMethod(s.viewer(), "move", Q_ARG(QVariant, -1), Q_ARG(QVariant, false));
        QCOMPARE(s.index(), 0);
        auto *held = s.viewer()->findChild<QQuickItem *>("heldImage");
        QVERIFY(held);
        QVERIFY(held->property("source").toString().isEmpty());
    }

    // Also the picture of it that drifts off.
    void removingABlurredPostKeepsItBlurred()
    {
        for (const char *kinds : {"sbs", "sss"}) {
            ShowScene s(kinds, "favorites", 1);
            auto *departure = s.viewer()->findChild<QQuickItem *>("departure");
            QVERIFY(departure);
            s.run("removeCurrent");
            QTRY_COMPARE(s.window()->property("posts").toList().size(), 2);
            QCOMPARE(departure->property("blurred").toBool(), kinds[1] == 'b');
        }
    }

    void onlyBlurredPostsLeft()
    {
        ShowScene s("bb");
        s.start();
        s.controller()->advanceBy(60000);
        QCOMPARE(s.index(), 0);
        QVERIFY(s.viewer()->property("blurred").toBool());
        QVERIFY(!s.running());
    }

    // The view's open post stays open while its list hides it: on to the first of the list.
    void startedOnAPostTheListHides()
    {
        ShowScene s("ssss", "gelbooru", 3);
        s.window()->setProperty("start", -1);
        s.window()->setProperty("posts", s.window()->property("posts").toList().mid(0, 3));
        PhoneScene::settle();
        QCOMPARE(s.viewer()->property("current").toMap()["id"].toString(), s.items()[3]);
        s.start();
        s.interval();
        QCOMPARE(s.viewer()->property("current").toMap()["id"].toString(), s.items()[0]);
        QVERIFY(s.running());
    }

    // --- steps ----------------------------------------------------------------------------------
    void aStepStartsTheIntervalOver()
    {
        ShowScene s("ssss");
        s.start();
        QVERIFY(s.ready());
        s.controller()->advanceBy(4000);
        QTest::keyClick(s.window(), Qt::Key_Right);
        QCOMPARE(s.index(), 1);
        QCOMPARE(s.controller()->progress(), 0.0);
        QVERIFY(s.ready());
        s.controller()->advanceBy(4000);
        QCOMPARE(s.index(), 1);
        QTest::keyClick(s.window(), Qt::Key_Left);
        QCOMPARE(s.index(), 0);
        QVERIFY(s.running());
    }

    void aSwipeStepsToo()
    {
        ShowScene s("ssss", "favorites", 0, PhoneScene::pixel);
        s.start();
        QVERIFY(s.ready());
        s.controller()->advanceBy(4000);
        s.swipe({330, 460}, {70, 460}, 150, false);
        s.controller()->advanceBy(5000); // not under the finger
        QCOMPARE(s.index(), 0);
        s.release({70, 460});
        QTRY_COMPARE(s.index(), 1);
        QTRY_COMPARE(s.viewer()->property("slideX").toReal(), 0.0);
        QCOMPARE(s.controller()->progress(), 0.0);
        QVERIFY(s.running());
    }

    void removingThePostGoesOn()
    {
        ShowScene s("ssss", "favorites", 1);
        s.start();
        QVERIFY(s.ready());
        s.controller()->advanceBy(4900);
        const QString gone = s.items()[1];
        s.run("removeCurrent");
        s.controller()->advanceBy(5000); // while it is being removed nothing moves
        QCOMPARE(s.viewer()->property("current").toMap()["id"].toString(), gone);
        QTRY_COMPARE(s.window()->property("posts").toList().size(), 3);
        QTRY_VERIFY(!s.viewer()->property("removing").toBool());
        QCOMPARE(s.index(), 1);
        QCOMPARE(s.viewer()->property("current").toMap()["id"].toString(), s.items()[2]);
        QVERIFY(s.running());
        QCOMPARE(s.controller()->progress(), 0.0);
        s.interval();
        QCOMPARE(s.index(), 2);
    }

    // --- what pauses it -------------------------------------------------------------------------
    void detailsAndZoomPause()
    {
        ShowScene s("sss");
        s.start();
        QVERIFY(s.ready());
        s.run("toggleDetails");
        QVERIFY(s.active() && !s.running());
        s.run("toggleDetails");
        QVERIFY(s.running());

        auto *zoom = s.stage()->property("zoom").value<QObject *>();
        QMetaObject::invokeMethod(zoom, "doubleClick", Q_ARG(double, 640), Q_ARG(double, 450));
        QTRY_VERIFY(!s.running());
        QTest::keyClick(s.window(), Qt::Key_Space); // Play all the same
        QVERIFY(s.running());
        QMetaObject::invokeMethod(zoom, "reset");
        QVERIFY(s.running());
    }

    // Play overrides what paused it then, not what came later.
    void zoomPausesAfterPlayingOverThePanel()
    {
        ShowScene s("sss");
        s.start();
        QVERIFY(s.ready());
        s.run("toggleDetails");
        QTest::keyClick(s.window(), Qt::Key_Space);
        QVERIFY(s.running());
        auto *zoom = s.stage()->property("zoom").value<QObject *>();
        QMetaObject::invokeMethod(zoom, "doubleClick", Q_ARG(double, 500), Q_ARG(double, 450));
        QTRY_VERIFY(!s.running());
        s.run("toggleDetails");
        PhoneScene::settle();
        QVERIFY(!s.running());
    }

    void theBarStaysWithItsList()
    {
        ShowScene s("sss");
        s.start();
        s.run("revealControls");
        QTRY_VERIFY(s.item("slideshowInterval"));
        s.tap(s.item("slideshowInterval"));
        QTRY_VERIFY(s.item("slideshowIntervals"));
        s.run("hideControls");
        QTest::qWait(400);
        QVERIFY(s.item("slideshowBar"));
        QVERIFY(!s.item("slideshowHairline"));
    }

    void popupsPause()
    {
        ShowScene s("sss");
        s.start();
        QVERIFY(s.ready());
        s.run("openPicker");
        QTRY_VERIFY(!s.running());
        s.run("closePicker");
        QTRY_VERIFY(s.running());
        QTest::qWait(250); // the picker has faded out

        s.run("revealControls");
        QTRY_VERIFY(s.item("slideshowInterval"));
        s.tap(s.item("slideshowInterval"));
        QTRY_VERIFY(!s.running());
        QTRY_VERIFY(s.item("slideshowIntervals"));
        QTest::qWait(250);
        s.tap(s.item("interval10"));
        QTRY_VERIFY(!s.item("slideshowIntervals"));
        QTRY_VERIFY(s.running());
        QCOMPARE(s.call("interval").toInt(), 10);
        QCOMPARE(s.controller()->property("intervalMs").toInt(), 10000);
    }

    void theMenuPauses()
    {
        ShowScene s("sss", "favorites", 0, PhoneScene::pixel);
        s.start();
        s.run("revealControls");
        QTRY_VERIFY(s.item("viewerMore"));
        s.tap(s.item("viewerMore"));
        QTRY_VERIFY(!s.running());
        QTest::qWait(250);
        s.call("closeTop"); // the menu, not the slideshow
        QTRY_VERIFY(s.running());
        s.tap(s.item("viewerDetails"));
        QTRY_VERIFY(!s.running());
        QTest::qWait(300);
        s.call("closeTop");
        QTRY_VERIFY(s.running());
    }

    void minimizedPauses()
    {
        ShowScene s("sss");
        s.start();
        s.window()->showMinimized();
        QTRY_VERIFY(!s.running());
        QVERIFY(s.active());
        s.window()->showNormal();
        QTRY_VERIFY(s.running());
    }

    // --- what stops it --------------------------------------------------------------------------
    void keysStartPauseAndStop()
    {
        ShowScene s("sss");
        QTest::keyClick(s.window(), Qt::Key_P);
        QVERIFY(s.running());
        QTest::keyClick(s.window(), Qt::Key_Space);
        QVERIFY(s.active() && !s.running());
        QTest::keyClick(s.window(), Qt::Key_Space);
        QVERIFY(s.running());
        QTest::keyClick(s.window(), Qt::Key_P);
        QVERIFY(!s.active());
    }

    void escapeOrder()
    {
        ShowScene s("sss");
        s.start();
        // Fullscreen only after it: the slideshow still goes first.
        QTest::keyClick(s.window(), Qt::Key_F);
        QTRY_VERIFY(s.viewer()->property("fullscreen").toBool());
        PhoneScene::settle();
        QVERIFY(s.active());
        s.call("closeTop");
        QVERIFY(!s.active());
        QVERIFY(s.viewer()->property("fullscreen").toBool());
        s.call("closeTop");
        QTRY_VERIFY(!s.viewer()->property("fullscreen").toBool());
        QVERIFY(!s.viewer()->property("closing").toBool());
        s.call("closeTop");
        QVERIFY(s.viewer()->property("closing").toBool());
    }

    void stopsWithItsSurroundings_data()
    {
        QTest::addColumn<QString>("what");
        for (const char *what : {"close", "view", "safe", "empty"})
            QTest::newRow(what) << what;
    }
    void stopsWithItsSurroundings()
    {
        QFETCH(QString, what);
        ShowScene s("sss", "gelbooru");
        s.start();
        QVERIFY(s.ready());
        s.controller()->advanceBy(4900);
        if (what == "close")
            s.run("requestClose");
        else if (what == "view")
            s.window()->setProperty("viewKey", "other");
        else if (what == "safe")
            s.call("safe", true);
        else
            s.window()->setProperty("posts", QVariantList());
        QTRY_VERIFY(!s.active());
        s.controller()->advanceBy(60000);
        QCOMPARE(s.index(), 0);
    }

    // --- video ----------------------------------------------------------------------------------
    void videoRules()
    {
        ShowScene s("vs");
        QObject *surface = s.surface();
        QVERIFY(surface->property("loop").toBool());
        s.start();
        QVERIFY(surface->property("slideshow").toBool());
        QVERIFY(!surface->property("loop").toBool());
        QVERIFY(!surface->property("forceMuted").toBool());
        QVERIFY(!surface->property("holdPlayback").toBool());
        s.call("setPrefs", 5, false);
        QVERIFY(surface->property("loop").toBool() && surface->property("forceMuted").toBool());
        QTest::keyClick(s.window(), Qt::Key_Space);
        QVERIFY(!s.running());
        QVERIFY(surface->property("holdPlayback").toBool());
        s.run("toggleSlideshow");
        QVERIFY(!surface->property("holdPlayback").toBool() && !surface->property("forceMuted").toBool());
    }

    // Stopped from the ⋮ menu, which holds the video while it is open, it plays on.
    void stoppingKeepsAVideoAsItWas()
    {
        for (const bool byUser : {false, true}) {
            ShowScene s("sssssv", "favorites", 5);
            s.start();
            QTRY_VERIFY(s.surface()->property("playing").toBool());
            if (byUser)
                QTest::keyClick(s.window(), Qt::Key_Space);
            else
                s.show()->setProperty("menuOpen", true);
            QVERIFY(!s.surface()->property("playing").toBool());
            s.run("toggleSlideshow");
            s.show()->setProperty("menuOpen", false);
            QTest::qWait(50);
            QCOMPARE(s.surface()->property("playing").toBool(), !byUser);
        }
    }

    void clickOnTheVideoPausesAndPlays()
    {
        ShowScene s("vs");
        s.start();
        for (const bool running : {false, true}) {
            QTest::mouseClick(s.window(), Qt::LeftButton, {}, QPoint(640, 300));
            QTRY_COMPARE(s.running(), running);
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        }
    }

    // --- from a gallery -------------------------------------------------------------------------
    void keyInAGallery_data()
    {
        QTest::addColumn<QString>("page");
        for (const char *page : {"favorites", "explore"})
            QTest::newRow(page) << page;
    }
    void keyInAGallery()
    {
        QFETCH(QString, page);
        AppScene s(page);
        QTest::keyClick(s.window(), Qt::Key_P);
        QVERIFY(s.playsFrom(0));
        // The viewer's from now on: its P stops, and closing it leaves the gallery's ready again.
        QTest::qWait(600);
        QTest::keyClick(s.window(), Qt::Key_P);
        QVERIFY(!s.viewer()->property("slideshow").value<QObject *>()->property("active").toBool());
        QMetaObject::invokeMethod(s.window(), "closeTop");
        QTRY_VERIFY(!s.viewer());
        s.select({4, 2});
        QTest::keyClick(s.window(), Qt::Key_P);
        QVERIFY(s.playsFrom(2));
    }

    void keyPassesOverBlurredPosts()
    {
        AppScene s("favorites");
        QVariantList posts = s.gallery()->property("posts").toList();
        for (int i : {0, 1}) {
            QVariantMap post = posts[i].toMap();
            post["blacklisted"] = true;
            posts[i] = post;
        }
        QQuickItem *view = s.shown("CollectionView");
        QVERIFY(view);
        view->setProperty("posts", posts);
        PhoneScene::settle();
        QTest::keyClick(s.window(), Qt::Key_P);
        QVERIFY(s.playsFrom(2));
    }

    void tileMenu()
    {
        AppScene s("favorites");
        QTest::mouseClick(s.window(), Qt::RightButton, {}, PhoneScene::center(s.tile(3)).toPoint());
        QTRY_VERIFY(s.menuEntry("Slideshow from here"));
        QTest::qWait(300);
        s.tap(s.menuEntry("Slideshow from here"));
        QVERIFY(s.playsFrom(3));
    }

    void phoneSelectionMenu()
    {
        AppScene s("favorites", PhoneScene::pixel);
        s.hold(s.tile(1));
        QTRY_VERIFY(s.gallery()->property("selecting").toBool());
        QMetaObject::invokeMethod(s.gallery(), "selectionMenu", Q_ARG(QVariant, QVariant::fromValue(s.gallery())));
        QTRY_VERIFY(s.menuEntry("Slideshow from here"));
        QTest::qWait(300);
        s.tap(s.menuEntry("Slideshow from here"));
        QVERIFY(s.playsFrom(1));
    }

    // --- the bar --------------------------------------------------------------------------------
    void barButtons()
    {
        ShowScene s("sss");
        s.start();
        s.run("revealControls");
        QTRY_VERIFY(s.item("slideshowBar"));
        s.tap(s.item("slideshowNext"));
        QCOMPARE(s.index(), 1);
        s.run("revealControls");
        QTRY_VERIFY(s.item("slideshowPrevious"));
        s.tap(s.item("slideshowPrevious"));
        QCOMPARE(s.index(), 0);
        s.run("revealControls");
        QTRY_VERIFY(s.item("slideshowPlay"));
        s.tap(s.item("slideshowPlay"));
        QVERIFY(!s.running() && s.active());
        s.tap(s.item("slideshowStop"));
        QVERIFY(!s.active());
        QTRY_VERIFY(!s.item("slideshowBar"));
        QVERIFY(!s.item("slideshowHairline"));
        QCOMPARE(s.window()->property("closed").toInt(), 0);
    }

    void restingShowsOnlyTheHairline()
    {
        ShowScene s("sss");
        s.start();
        QVERIFY(s.ready());
        s.run("hideControls");
        QTRY_VERIFY(!s.item("slideshowBar"));
        s.controller()->advanceBy(2500);
        QQuickItem *line = s.item("slideshowHairline");
        QVERIFY(line);
        QCOMPARE(line->height(), 2.0);
        QVERIFY(qAbs(line->width() - kDesktop.width() / 2.0) <= 1);
        QCOMPARE(line->mapToScene(QPointF(0, 2)).y(), qreal(kDesktop.height()));
    }

    void phoneBarFits()
    {
        for (int width : {411, 360}) {
            for (const char *kinds : {"ssss", "vsss"}) {
                ShowScene s(kinds, "favorites", 0, {width, 918});
                QMetaObject::invokeMethod(s.window(), "inset");
                s.start();
                s.run("revealControls");
                QTRY_VERIFY(s.item("slideshowBar"));
                PhoneScene::settle();
                QQuickItem *bar = s.item("slideshowBar");
                QCOMPARE(outside(s.window()->contentItem()), QString());
                QCOMPARE(overflowing(bar), QString());
                QCOMPARE(smallTargets(bar), QString());
                QCOMPARE(underInsets(s.window()->contentItem(), {"slideshowBar", "videoBar"}), QString());
                const QRectF r = bar->mapRectToScene(bar->boundingRect());
                if (QQuickItem *video = s.item("videoBar"))
                    QVERIFY(!video->mapRectToScene(video->boundingRect()).intersects(r));
                else
                    QCOMPARE(kinds[0], 's');
                s.shot(QString("slideshow-") + kinds[0]);
                s.tap(s.item("slideshowInterval"));
                QTRY_VERIFY(s.item("slideshowIntervals"));
                QTest::qWait(300);
                QCOMPARE(outside(s.window()->contentItem()), QString());
                QCOMPARE(smallTargets(s.item("slideshowIntervals")), QString());
                s.shot("slideshow-intervals");
            }
        }
    }

    void aTapTogglesThePhoneBar()
    {
        ShowScene s("sss", "favorites", 0, PhoneScene::pixel);
        s.start();
        s.run("hideControls");
        QTRY_VERIFY(!s.item("slideshowBar"));
        const auto tap = [&] {
            s.tap(QPointF(205, 460));
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
        };
        tap();
        QTRY_VERIFY(s.item("slideshowBar"));
        tap();
        QTRY_VERIFY(!s.item("slideshowBar"));
        QVERIFY(s.running());
    }
};

QTEST_MAIN(TstSlideshow)
#include "tst_slideshow.moc"
