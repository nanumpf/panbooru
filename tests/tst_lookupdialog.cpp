// "Find on Gelbooru" with the real QML module: window, drop zone, paste, Settings and tile menu,
// on the desktop and in the phone layout.

#include "phonescene.h"

#include "backend/lookup/imagelookupservice.h"

#include <QClipboard>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QQmlExtensionPlugin>
#include <QUrlQuery>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using namespace phone;
using panbooru::backend::ImageLookupService;

namespace
{
constexpr const char *kShell = R"(
    property bool ready: Workspace.phase === "ready"
    property string page: Router.page
    property string section: Router.params.section || ""
    property string mode: Workspace.activeView.mode || ""
    property string viewed: Workspace.activeView.postId || ""
    property string query: Workspace.activeView.query || ""
    property int layers: Layers.depth
    property string settingsSection: ""
    function create() { Workspace.createWorkspace("Test", false); }
    function leave() { Workspace.switchWorkspace(); }
    function search(tag) { Workspace.replaceTag(tag); }
    function loaded() { return Workspace.postCount(Workspace.activeId); }
    function go(page) { Router.go(page); }
    AppShell { anchors.fill: parent }
)";

constexpr const char *kGallery = R"(
    function items(post) { return gallery._menuItems(post).map(i => i.id + ":" + i.label).join(","); }
    Gallery { id: gallery; anchors.fill: parent; source: "gelbooru" }
)";

QImage red()
{
    QImage image(300, 400, QImage::Format_RGB32);
    image.fill(Qt::red);
    return image;
}

class LookupScene : public PhoneScene
{
public:
    QByteArray sauce = R"({"header":{"status":0,"long_remaining":61},"results":[]})";
    int sauceStatus = 200;
    bool hold = false;
    bool gone = false; ///< searches (not lookups by id) find nothing
    QList<int> posts;
    FakeHttpServer gelbooru{[this](const FakeRequest &r) {
        const QUrlQuery q(QUrl(QString::fromUtf8(r.target)).query());
        const QString tags = q.queryItemValue("tags", QUrl::FullyDecoded);
        QJsonArray out;
        if (q.queryItemValue("s") == "post")
            for (int id : posts)
                if (q.queryItemValue("id").toInt() == id || (!gone && (tags.contains("id:" + QString::number(id)) || tags.contains("cat"))))
                    out.append(QJsonObject{{"id", id}, {"md5", QString(32, 'a')}, {"rating", "general"},
                                           {"width", 2400}, {"height", 3200}, {"tags", "cat"},
                                           {"file_url", QString("https://img3.gelbooru.com/images/aa/bb/%1.png").arg(id)}});
        QJsonObject root{{"@attributes", QJsonObject{{"count", out.size()}}}};
        if (!out.isEmpty())
            root.insert("post", out);
        return FakeResponse::json(200, QJsonDocument(root).toJson());
    }};
    FakeHttpServer saucenao{[this](const FakeRequest &) {
        FakeResponse r = FakeResponse::json(sauceStatus, sauce);
        r.hold = hold;
        return r;
    }};

    explicit LookupScene(QSize size) : PhoneScene(kShell, size)
    {
        auto *f = qobject_cast<panbooru::backend::GelbooruFetcher *>(backend().backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(gelbooru.baseUrl()));
        f->setTestHostOverride("saucenao.com", QUrl(saucenao.baseUrl()));
        f->setBackoff(1, 1);
        QMetaObject::invokeMethod(window(), "create");
        if (!QTest::qWaitFor([this] { return window()->property("ready").toBool(); }))
            qFatal("no workspace");
        settle();
    }
    ImageLookupService *service() { return backend().svc<ImageLookupService>(); }
    void saveKey()
    {
        if (!awaitReply([&](panbooru::backend::Reply r) { service()->saveKey("abc123", r); }).ok)
            qFatal("no key");
    }
    void lookUp()
    {
        service()->lookUpImage(red());
        if (!QTest::qWaitFor([this] { return !service()->running(); }))
            qFatal("no end");
        settle();
    }
    void matches(const QList<QPair<int, int>> &list)
    {
        QStringList results;
        for (const auto &[id, similarity] : list) {
            posts << id;
            results << QString(R"({"header":{"similarity":"%1"},"data":{"gelbooru_id":%2}})")
                           .arg(similarity).arg(id);
        }
        sauce = R"({"header":{"status":0,"long_remaining":61},"results":[)" +
                results.join(',').toUtf8() + "]}";
    }
    QString said(const QString &name) const
    {
        QQuickItem *i = item(name);
        return i ? i->property("text").toString() : QString();
    }
    bool isOpen() const { return item("lookupClose") != nullptr; }
    QList<QQuickItem *> tiles() const
    {
        QList<QQuickItem *> out;
        QQuickItem *root = window()->contentItem();
        while (root->parentItem())
            root = root->parentItem();
        walk(root, [&](QQuickItem *i) {
            if (i->objectName() == "lookupMatch")
                out << i;
        });
        return out;
    }
    QVariant get(const char *name) const { return window()->property(name); }
    /// A drag from another app over `at`, and its drop.
    bool dragOver(const QMimeData &data, QPoint at)
    {
        QDragEnterEvent enter(QPointF(at), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window(), &enter);
        QDragMoveEvent move(QPointF(at), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window(), &move);
        return move.isAccepted();
    }
    void leave()
    {
        QDragLeaveEvent event;
        QCoreApplication::sendEvent(window(), &event);
    }
    void drop(const QMimeData &data, QPoint at)
    {
        QDropEvent event(QPointF(at), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window(), &event);
    }
};

QQuickItem *overlayOf(const LookupScene &scene)
{
    QQuickItem *i = scene.item("lookupClose");
    while (i && i->parentItem() && !i->inherits("QQuickPopupItem"))
        i = i->parentItem();
    return i;
}
} // namespace

class TstLookupDialog : public QObject
{
    Q_OBJECT
    static void sizes()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("desktop") << QSize(1280, 860);
        QTest::newRow("phone") << PhoneScene::pixel;
        QTest::newRow("narrow phone") << QSize(360, 640);
    }
    static void fits(const LookupScene &scene, bool phone)
    {
        QQuickItem *dialog = overlayOf(scene);
        QVERIFY(dialog);
        QCOMPARE(overflowing(dialog), QString());
        const QRectF r = dialog->mapRectToScene(QRectF(0, 0, dialog->width(), dialog->height()));
        QVERIFY(r.left() >= 16 && r.right() <= scene.window()->width() - 16);
        QVERIFY(r.top() >= 0 && r.bottom() <= scene.window()->height());
        if (phone)
            QCOMPARE(smallTargets(dialog), QString());
    }

private slots:
    void everyState_data() { sizes(); }
    void everyState()
    {
        QFETCH(QSize, size);
        const bool phone = size.width() < 700;
        LookupScene scene(size);
        QVERIFY(!scene.isOpen());
        // No key. The window is there at once, in full.
        scene.service()->lookUpImage(red());
        QVERIFY(scene.isOpen());
        QCOMPARE(overlayOf(scene)->opacity(), 1.0);
        QCOMPARE(overlayOf(scene)->scale(), 1.0);
        QCOMPARE(scene.said("lookupMessage"), "Asking SauceNAO");
        QVERIFY(!scene.item("lookupAction"));
        QTRY_COMPARE(scene.said("lookupAction"), "Open Settings");
        PhoneScene::settle();
        fits(scene, phone);
        scene.shot("lookup-nokey");
        scene.tap(scene.item("lookupAction"));
        PhoneScene::settle();
        QVERIFY(!scene.isOpen());
        QCOMPARE(scene.get("page").toString(), "settings");
        QCOMPARE(scene.get("section").toString(), "image-lookup");
        const int layers = scene.get("layers").toInt(); // a phone's open section is one

        scene.saveKey();
        scene.lookUp();
        QCOMPARE(scene.said("lookupMessage"), "No match found.");
        QCOMPARE(scene.said("lookupSearchesLeft"), "61 SauceNAO searches left today");
        QVERIFY(!scene.item("lookupAction"));
        fits(scene, phone);
        scene.shot("lookup-none");

        scene.sauceStatus = 503;
        scene.lookUp();
        QCOMPARE(scene.said("lookupMessage"), "SauceNAO can't be reached.");
        QVERIFY(!scene.item("lookupSearchesLeft"));
        fits(scene, phone);
        QTest::qWait(10);
        scene.sauceStatus = 200;
        scene.tap(scene.item("lookupAction")); // Retry
        QTRY_COMPARE(scene.said("lookupMessage"), "No match found.");

        scene.sauceStatus = 429;
        scene.sauce = R"({"header":{"status":-2,"message":"Daily Search Limit Exceeded"}})";
        scene.lookUp();
        QCOMPARE(scene.said("lookupDetail"), "Try again tomorrow.");
        fits(scene, phone);
        scene.shot("lookup-limit");
        scene.tap(scene.item("lookupClose"));
        PhoneScene::settle();
        QVERIFY(!scene.isOpen());
        QCOMPARE(scene.get("layers").toInt(), layers);
    }

    void aMatchOpensInTheViewer_data() { sizes(); }
    void aMatchOpensInTheViewer()
    {
        QFETCH(QSize, size);
        LookupScene scene(size);
        scene.saveKey();
        scene.matches({{11, 82}, {12, 78}, {13, 71}, {14, 58}});
        scene.lookUp();
        const auto tiles = scene.tiles();
        QCOMPARE(tiles.size(), 4);
        // Four in a row, or two by two.
        const int across = int(std::count_if(tiles.begin(), tiles.end(), [&](QQuickItem *t) {
            return t->mapToScene({}).y() == tiles.first()->mapToScene({}).y();
        }));
        QCOMPARE(across, size.width() < 700 ? 2 : 4);
        fits(scene, size.width() < 700);
        scene.shot("lookup-matches");
        scene.tap(tiles.at(1));
        QTRY_COMPARE(scene.get("mode").toString(), "viewer");
        QCOMPARE(scene.get("viewed").toString(), "12");
        QCOMPARE(scene.get("query").toString(), "id:12");
        QCOMPARE(scene.get("page").toString(), "explore");
        QVERIFY(!scene.isOpen());
    }

    void theOneMatchOpensFromAnyPage()
    {
        LookupScene scene({1280, 860});
        scene.saveKey();
        QMetaObject::invokeMethod(scene.window(), "go", Q_ARG(QVariant, "favorites"));
        PhoneScene::settle();
        scene.matches({{11, 92}});
        scene.lookUp();
        QTRY_COMPARE(scene.get("mode").toString(), "viewer");
        QCOMPARE(scene.get("viewed").toString(), "11");
        QCOMPARE(scene.get("page").toString(), "explore");
        QVERIFY(!scene.isOpen());
    }

    void aRunningSlideshowWaitsBehindTheWindow()
    {
        LookupScene scene({1280, 860});
        scene.saveKey();
        scene.matches({{11, 92}});
        scene.lookUp();
        QTRY_COMPARE(scene.get("mode").toString(), "viewer");
        QObject *slideshow = nullptr;
        QTRY_VERIFY(([&] {
            walk(scene.window()->contentItem(), [&](QQuickItem *i) {
                if (QObject *o = i->property("slideshow").value<QObject *>())
                    if (o->property("controller").isValid())
                        slideshow = o;
            });
            return slideshow != nullptr;
        }()));
        QMetaObject::invokeMethod(slideshow, "start");
        auto *controller = slideshow->property("controller").value<QObject *>();
        QVERIFY(controller);
        QVERIFY(slideshow->property("active").toBool());
        QVERIFY(!controller->property("blocked").toBool());
        QGuiApplication::clipboard()->setImage(red());
        scene.sauce = R"({"header":{"status":0,"long_remaining":61},"results":[]})";
        QTest::keySequence(scene.window(), QKeySequence::Paste);
        QVERIFY(scene.isOpen());
        QVERIFY(controller->property("blocked").toBool());
        // Escape closes the window first, not the slideshow.
        QTest::keyClick(scene.window(), Qt::Key_Escape);
        PhoneScene::settle();
        QVERIFY(!scene.isOpen());
        QVERIFY(slideshow->property("active").toBool());
        QVERIFY(!controller->property("blocked").toBool());
        QGuiApplication::clipboard()->clear();
    }

    /// The found post's view comes back empty: a later search in it must not open the viewer.
    void aFoundPostThatDoesNotLoadIsForgotten()
    {
        LookupScene scene({1280, 860});
        scene.saveKey();
        scene.matches({{11, 92}});
        scene.gone = true;
        scene.lookUp();
        QTRY_COMPARE(scene.get("query").toString(), "id:11");
        PhoneScene::settle();
        scene.gone = false;
        QMetaObject::invokeMethod(scene.window(), "search", Q_ARG(QVariant, "cat"));
        const auto loaded = [&] {
            QVariant n;
            QMetaObject::invokeMethod(scene.window(), "loaded", Q_RETURN_ARG(QVariant, n));
            return n.toInt();
        };
        QTRY_COMPARE(loaded(), 1);
        PhoneScene::settle();
        QVERIFY(scene.get("mode").toString() != "viewer");
    }

    void escapeAndBackCancel_data() { sizes(); }
    void escapeAndBackCancel()
    {
        QFETCH(QSize, size);
        LookupScene scene(size);
        scene.saveKey();
        QMetaObject::invokeMethod(scene.window(), "go", Q_ARG(QVariant, "favorites"));
        PhoneScene::settle();
        scene.hold = true;
        for (const int key : {int(Qt::Key_Escape), int(Qt::Key_Back)}) {
            scene.service()->lookUpImage(red());
            QTRY_COMPARE(scene.saucenao.held(), 1);
            QVERIFY(scene.isOpen());
            QTest::keyClick(scene.window(), Qt::Key(key));
            PhoneScene::settle();
            QVERIFY2(!scene.isOpen(), key == Qt::Key_Back ? "back" : "escape");
            QCOMPARE(scene.service()->status().state, ImageLookupService::State::Idle);
            scene.saucenao.release();
        }
        QCOMPARE(scene.get("page").toString(), "favorites"); // Back closed only the window
    }

    void leavingTheWorkspaceEndsIt()
    {
        LookupScene scene({1280, 860});
        scene.saveKey();
        scene.lookUp();
        QVERIFY(scene.isOpen());
        QMetaObject::invokeMethod(scene.window(), "leave");
        QTRY_VERIFY(!scene.isOpen());
        QCOMPARE(scene.service()->status().state, ImageLookupService::State::Idle);
    }

    void dropping()
    {
        LookupScene scene({1280, 860});
        const QPoint page(800, 400), sidebar(100, 500);
        QMimeData image;
        image.setImageData(red());
        QMimeData link;
        link.setUrls({QUrl("https://gelbooru.com/index.php?page=post&s=view&id=1")});
        QMimeData tile;
        tile.setData("application/x-panbooru-posts", "{}");
        tile.setImageData(red());

        QVERIFY(!scene.item("lookupDropHint"));
        QVERIFY(scene.dragOver(image, page));
        QVERIFY(scene.item("lookupDropHint"));
        scene.shot("lookup-drop");
        scene.leave();
        QVERIFY(!scene.item("lookupDropHint"));
        for (const QMimeData *other : {&link, &tile}) {
            QVERIFY(!scene.dragOver(*other, page));
            QVERIFY(!scene.item("lookupDropHint"));
            scene.leave();
        }
        QVERIFY(!scene.dragOver(image, sidebar));
        scene.leave();

        QVERIFY(scene.dragOver(image, page));
        scene.drop(image, page);
        QVERIFY(!scene.item("lookupDropHint"));
        QVERIFY(scene.isOpen());
        QTRY_VERIFY(!scene.service()->running());
        // Another one while the window is open replaces it, on the window too.
        QVERIFY(scene.dragOver(image, page));
        QVERIFY(scene.item("lookupDropHint"));
        scene.leave();
        QVERIFY(!scene.dragOver(link, page));
        scene.leave();
        QVERIFY(scene.dragOver(image, QPoint(640, 430)));
        scene.drop(image, page);
        QVERIFY(scene.service()->running());
    }

    void pasting()
    {
        LookupScene scene({1280, 860});
        QGuiApplication::clipboard()->setText("cat");
        QTest::keySequence(scene.window(), QKeySequence::Paste);
        QVERIFY(!scene.isOpen());
        QGuiApplication::clipboard()->setImage(red());
        // In a text field it is the field's.
        QMetaObject::invokeMethod(scene.window(), "go", Q_ARG(QVariant, "settings"));
        PhoneScene::settle();
        QQuickItem *field = nullptr;
        walk(scene.window()->contentItem(), [&](QQuickItem *i) {
            if (i->property("placeholderText").toString() == "Search settings")
                field = i;
        });
        QVERIFY(field);
        field->forceActiveFocus();
        QTest::keySequence(scene.window(), QKeySequence::Paste);
        QVERIFY(!scene.isOpen());
        field->setFocus(false);
        PhoneScene::settle();
        QTest::keySequence(scene.window(), QKeySequence::Paste);
        QVERIFY(scene.isOpen());
        QTRY_VERIFY(!scene.service()->running());
        PhoneScene::settle();
        // And again in the window itself.
        QTest::keySequence(scene.window(), QKeySequence::Paste);
        QVERIFY(scene.service()->running());
        QGuiApplication::clipboard()->clear();
    }

    void theSettingsSection_data() { sizes(); }
    void theSettingsSection()
    {
        QFETCH(QSize, size);
        LookupScene scene(size);
        scene.service()->lookUpImage(red());
        QTRY_COMPARE(scene.said("lookupAction"), "Open Settings");
        scene.tap(scene.item("lookupAction"));
        QTRY_VERIFY(scene.item("sauceKeyField"));
        QTRY_COMPARE(scene.said("sauceKeyState"), "No key saved");
        QVERIFY(!scene.item("sauceKeyRemove"));
        QQuickItem *field = scene.item("sauceKeyField");
        QCOMPARE(field->property("echoMode").toInt(), 2); // Password
        field->setProperty("text", "abc123");
        QMetaObject::invokeMethod(scene.item("sauceKeySave"), "clicked");
        QTRY_COMPARE(scene.said("sauceKeyState"), "Key saved");
        QTRY_COMPARE(field->property("text").toString(), "");
        QCOMPARE(field->property("placeholderText").toString(), "Enter to replace");
        PhoneScene::settle();
        QCOMPARE(outside(scene.window()->contentItem()), QString());
        scene.shot("lookup-settings");
        // Settings opened at the section, not at its top.
        const auto top = [&] { return field->mapToScene({}).y(); };
        QTRY_VERIFY2(top() > 0 && top() + field->height() < size.height(),
                     qPrintable(QString::number(top())));
        QMetaObject::invokeMethod(scene.item("sauceKeyRemove"), "clicked");
        QTRY_COMPARE(scene.said("sauceKeyState"), "No key saved");
        QCOMPARE(scene.saucenao.requests().size(), 0);
    }

    void theTileMenu_data() { sizes(); }
    void theTileMenu()
    {
        QFETCH(QSize, size);
        PhoneScene scene(kGallery, size);
        const auto items = [&](const QVariantMap &post) {
            QVariant out;
            QMetaObject::invokeMethod(scene.window(), "items", Q_RETURN_ARG(QVariant, out),
                                      Q_ARG(QVariant, post));
            return out.toString();
        };
        QVERIFY(items({{"id", "tbib.org:5"}}).contains("find:Find on Gelbooru"));
        QVERIFY(!items({{"id", "5"}}).contains("find:"));
    }
};

QTEST_MAIN(TstLookupDialog)
#include "tst_lookupdialog.moc"
