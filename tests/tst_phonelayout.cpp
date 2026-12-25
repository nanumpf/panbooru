// The compact (phone) layout of the shared controls and the library pages, with the real QML
// module at a phone's window size (docs/superpowers/specs/2026-12-22-phone-screens-design.md).

#include "phonescene.h"
#include "steadymotion.h"

#include "backend/jobs/originalstore.h"
#include "backend/library/albumservice.h"

#include <QElapsedTimer>
#include <QQmlExtensionPlugin>

#include <functional>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using namespace phone;

namespace
{
constexpr const char *kControls = R"(
    Column {
        objectName: "controls"
        PbButton { objectName: "button"; text: "Button" }
        PbButton { objectName: "iconButton"; text: "Button"; iconName: "plus" }
        PbTextField { objectName: "field"; width: 200 }
        PbComboBox { objectName: "combo"; model: ["One"] }
        PbSwitch { objectName: "switch" }
        PbCheckBox { objectName: "check"; text: "Check" }
        PbSlider { objectName: "slider" }
        TaskButton { objectName: "task"; text: "Task" }
    }
)";

constexpr const char *kCollections = R"(
    property string albumId
    FavoritesPage { anchors.fill: parent; visible: window.albumId === "" }
    AlbumPage {
        anchors.fill: parent
        visible: window.albumId !== ""
        params: ({ id: window.albumId })
    }
)";

constexpr const char *kRows = R"(
    property var log: []
    function note(what) { log = log.concat(what); }
    Column {
        width: 280
        CollectionCard {
            objectName: "card"
            width: 168; height: 200
            title: "Cats"
            onActivated: window.note("open")
            onMenuRequested: window.note("menu")
        }
        AlbumRow {
            objectName: "albumRow"
            label: "Cats"
            closable: true
            onActivated: window.note("open")
            onContextRequested: window.note("menu")
        }
        NavRow {
            objectName: "navRow"
            label: "cat_ears"
            closable: true
            draggable: true
            onActivated: window.note("open")
            onContextRequested: window.note("menu")
            onDragMoved: window.note("drag")
        }
        NavRow {
            objectName: "onlyRow"
            label: "dog_ears"
            onActivated: window.note("open")
            onContextRequested: window.note("menu")
        }
    }
)";

constexpr const char *kLibrary = R"(
    property bool saved: false
    readonly property var page: saved ? searches : albums
    readonly property int selectedCount: page.selectedCount
    AlbumsPage { id: albums; anchors.fill: parent; visible: !window.saved }
    SavedPage { id: searches; anchors.fill: parent; visible: window.saved }
    CoverEditor { id: cover }
    ImportDownloadSheet { id: importSheet; info: ({ ok: true, name: "Cats and dogs", posts: 1200, existing: 40, missingFiles: 3 }) }
    DownloadSheet { id: download }
    function fill(count) {
        const name = "A collection with a long name that goes on and on until it is eighty wide, yes";
        const list = [];
        for (let i = 0; i < count; ++i)
            list.push({ id: "c" + i, name: i === 1 ? name : "Cats " + i, itemCount: i, pinned: i === 1, cover: [],
                        createdAt: 100 - i, updatedAt: 100 - i, type: "search", query: "cat_ears", booru: "gelbooru" });
        albums.albums = list;
        albums.loaded = true;
        searches.searches = list;
        searches.loaded = true;
    }
    function dialog(which) {
        if (which === "cover")
            cover.openWith([null, null, null, null], Array.from({ length: 30 }, (_, i) =>
                ({ itemId: "i" + i, src: null, available: false, tags: ["a"] })));
        else if (which === "import")
            importSheet.open();
        else if (which === "download")
            download.openWith({ source: "saved-search", booru: "gelbooru", query: "cat_ears" },
                              "cat_ears dog_ears a_long_search_that_goes_on_and_on", []);
    }
)";

constexpr const char *kShell = R"(
    property bool ready: Workspace.phase === "ready"
    function create() { Workspace.createWorkspace("Test", true); }
    function toggle() { Shell.toggleSidebar(); }
    function go(page) { Router.go(page); }
    AppShell { anchors.fill: parent }
)";

constexpr const char *kSheet = R"(
    function openSheet() { sheet.open(); }
    function closeSheet() { sheet.close(); }
    BottomSheet {
        id: sheet
        title: "Filters"
        Item { objectName: "sheetBody"; width: parent.width; height: 200 }
    }
)";

/// The places `at` was seen at, each once, from the start of its motion until it has stayed at one
/// for `ms`.
QList<qreal> places(const std::function<qreal()> &at, int ms = 450)
{
    QList<qreal> seen{at()};
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < (seen.size() > 1 ? ms : 5000)) {
        QTest::qWait(5);
        if (at() != seen.last()) {
            seen << at();
            timer.start();
        }
    }
    return seen;
}
/// How many of `seen` lie between `a` and `b`.
int between(const QList<qreal> &seen, qreal a, qreal b)
{
    return int(std::count_if(seen.begin(), seen.end(), [&](qreal v) {
        return v > std::min(a, b) + 1 && v < std::max(a, b) - 1; }));
}
QByteArray print(const QList<qreal> &seen)
{
    QString out;
    QDebug(&out) << seen;
    return out.toUtf8();
}

/// The dialog's box, title and buttons included.
QQuickItem *dialogBox(const PhoneScene &scene)
{
    QQuickItem *box = nullptr;
    walk(scene.window()->contentItem(), [&](QQuickItem *item) {
        if (item->inherits("QQuickPopupItem"))
            box = item;
    });
    return box;
}
/// The shown button `text` or icon button labelled so.
QQuickItem *button(const PhoneScene &scene, const QString &text)
{
    QQuickItem *hit = nullptr;
    walk(scene.window()->contentItem(), [&](QQuickItem *item) {
        if (item->inherits("QQuickAbstractButton")
            && (item->property("text").toString() == text || item->property("label").toString() == text))
            hit = item;
    });
    return hit;
}
/// The shown text item saying `text`.
QQuickItem *label(const PhoneScene &scene, const QString &text)
{
    QQuickItem *hit = nullptr;
    walk(scene.window()->contentItem(), [&](QQuickItem *item) {
        if (item->inherits("QQuickText") && item->property("text").toString() == text)
            hit = item;
    });
    return hit;
}
QList<QQuickItem *> cards(const PhoneScene &scene)
{
    QList<QQuickItem *> out;
    walk(scene.window()->contentItem(), [&](QQuickItem *item) {
        if (QByteArray(item->metaObject()->className()).startsWith("CollectionCard"))
            out << item;
    });
    // The list also keeps cards just out of sight.
    out.removeIf([&](const QQuickItem *card) {
        const qreal y = PhoneScene::center(card).y();
        return y < 200 || y > scene.window()->height();
    });
    return out;
}

/// The whole app: the shell with its drawer and pages, the toasts and the task cards.
constexpr const char *kApp = R"(
    readonly property bool ready: Workspace.phase === "ready"
    property bool toastRan: false
    function start() { Router.go("explore"); Workspace.createWorkspace("Phone", false); }
    function go(page) { Router.go(page); }
    function drawer(on) { if (on) Shell.openDrawer(); else Shell.closeDrawer(); }
    function workspaces() { Workspace.switchWorkspace(); }
    function toast() {
        Toasts.show("A message that is long enough to need more than one line on a phone, truly",
                    { id: "t", action: { label: "Open", run: function () { window.toastRan = true; } } });
    }
    function tasks() {
        const v = logic.update({
            jobs: [{ id: "d1", state: "leased", progress: 0.4, error: "", itemId: "i1", postId: null },
                   { id: "d2", state: "failed", progress: 0, error: "The server closed the connection", itemId: "i2", postId: null }],
            transfer: { loaded: 40e6, total: 90e6, bytesPerSecond: 2e6 },
            imports: [{ id: "a1", state: "leased", operation: "add", source: "query", albumId: "a",
                        destinationName: "An album with quite a long name for one line", destinationKind: "album",
                        addedCount: 710, examined: 1000, total: 1840 }] });
        list.t = v;
        taskPop.openAt(window.contentItem, 100, 100);
    }
    function setAndroid(on) { Shell.android = on; }
    function pick() { picker.openFor(corner, [{ remoteId: "1", tags: [], width: 10, height: 10 }], {}); }
    /// The picker for library item `id` (post 1), with quick add for the view, as Explore opens it.
    function pickItem(id) {
        picker.openFor(corner, [{ remoteId: "1", itemId: id, tags: [], width: 10, height: 10 }],
                       { viewId: Workspace.activeId });
    }
    property alias picker: picker
    readonly property string quickAlbum: (Selection.quickRevision, Selection.quickTarget(Workspace.activeId).id || "")
    TaskLogic { id: logic }
    ImportDownloadSheet { id: importSheet; info: ({ ok: true, name: "Cats", posts: 12, existing: 0, missingFiles: 0 }) }
    function importDownload() { importSheet.open(); }
    AppShell { anchors.fill: parent }
    Toaster {}
    Item { id: corner; x: parent.width - 48; y: 60; width: 48; height: 48 }
    AlbumPicker { id: picker }
    Popover {
        id: taskPop
        TaskList { id: list; objectName: "taskList"; width: Math.min(320, window.width - 20) }
    }
)";

class AppScene : public PhoneScene
{
public:
    explicit AppScene(QSize size = pixel) : PhoneScene(QByteArray(kApp) + kInsets, size)
    {
        call("start");
        if (!QTest::qWaitFor([this] { return window()->property("ready").toBool(); }))
            qFatal("no workspace");
        QTest::qWait(300);
    }
    void call(const char *function) { QMetaObject::invokeMethod(window(), function); }
    void call(const char *function, const QVariant &value)
    {
        QMetaObject::invokeMethod(window(), function, Q_ARG(QVariant, value));
        QTest::qWait(400);
    }
    QQuickItem *root() const { return window()->contentItem(); }
};

/// The whole app with `count` albums and the album picker open for a favorite that is in none.
class PickerScene : public AppScene
{
public:
    PickerScene(int count, QSize size) : AppScene(size)
    {
        // The favorite's original is never fetched: no host resolves.
        qobject_cast<panbooru::backend::GelbooruFetcher *>(backend().backend->fetcher())
            ->setTestResolver([](const QString &) { return QList<QHostAddress>(); });
        for (int i = 0; i < count; ++i) {
            const auto made = runOn(*backend().backend, &panbooru::backend::AlbumService::createAlbum,
                                    QString("Album %1").arg(i, 2, 10, QLatin1Char('0')));
            if (!made.ok)
                qFatal("no album: %s", qPrintable(made.message));
        }
        m_item = makeItem(backend(), "1", "one.jpg");
        call("pickItem", m_item);
        if (!QTest::qWaitFor([&] { return picker()->property("opened").toBool()
                                          && picker()->property("entries").toList().size() == count; }))
            qFatal("the picker did not open");
        QTest::qWait(300);
    }
    QObject *picker() const { return window()->property("picker").value<QObject *>(); }
    /// The album in row `index`, "" for the line between them.
    QString rowName(int index) const
    {
        return picker()->property("entries").toList().value(index).toMap().value("album").toMap()
            .value("name").toString();
    }
    bool saved() const
    {
        return !picker()->property("busy").toBool() && picker()->property("pending").toMap().isEmpty();
    }
    /// Names of the albums the post is in, from the library.
    QStringList albumsWithPost()
    {
        QSet<QString> ids;
        for (const QJsonValue &row : svc::memberships(*backend().backend, m_item, "1").data.toObject()
                                         .value("memberships").toArray())
            ids << row.toObject().value("albumId").toString();
        QStringList out;
        for (const QJsonValue &album : svc::listAlbums(*backend().backend).data.toObject().value("albums").toArray())
            if (ids.contains(album.toObject().value("id").toString()))
                out << album.toObject().value("name").toString();
        return out;
    }
    QQuickItem *list() const
    {
        QQuickItem *hit = nullptr;
        walk(root(), [&](QQuickItem *item) {
            if (item->objectName() != "pickerRow")
                return;
            for (hit = item; hit && !hit->inherits("QQuickListView");)
                hit = hit->parentItem();
        });
        return hit;
    }

private:
    QString m_item;
};

/// Width of the shown page heading `text`, 0 when there is none.
qreal titleWidth(const PhoneScene &scene, const QString &text)
{
    qreal width = 0;
    walk(scene.window()->contentItem(), [&](QQuickItem *item) {
        if (item->property("text").toString() == text && item->property("font").value<QFont>().pixelSize() == 22)
            width = item->width();
    });
    return width;
}
} // namespace

class TstPhoneLayout : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase() { isolateSettings(m_settingsDir); }
    void init() { QTest::failOnWarning(QRegularExpression("Error:|Binding loop|Unable to assign")); }

    // It slides in and out, every time it is opened.
    void sheetSlidesEveryTime()
    {
        const SteadyMotion steady;
        PhoneScene scene(kSheet);
        QQuickItem *body = nullptr;
        qreal rest = 0;
        for (int round = 0; round < 3; ++round) {
            QMetaObject::invokeMethod(scene.window(), "openSheet");
            QTRY_VERIFY(body = scene.item("sheetBody"));
            const auto top = [&] { return body->isVisible() ? body->mapToScene(QPointF()).y() : 2000; };
            const auto in = places(top);
            if (round == 0)
                rest = in.last();
            QVERIFY2(rest < 918 - 200, print(in));
            QVERIFY2(in.last() == rest, print(in));
            QVERIFY2(between(in, 918, rest) >= 3, print(in));
            QMetaObject::invokeMethod(scene.window(), "closeSheet");
            const auto out = places(top);
            QVERIFY2(between(out, rest, 918) >= 3, print(out));
            QVERIFY(!scene.item("sheetBody"));
        }
    }

    // So does a popover that opens as a sheet.
    void popoverSheetSlidesEveryTime()
    {
        const SteadyMotion steady;
        PhoneScene scene(R"(
            function openIt() { pop.openAt(window.contentItem, 10, 10); }
            function closeIt() { pop.closeExplicit(); }
            Popover { id: pop; Item { objectName: "popBody"; width: 400; implicitWidth: 400; height: 200 } }
        )");
        QQuickItem *body = nullptr;
        for (int round = 0; round < 2; ++round) {
            QMetaObject::invokeMethod(scene.window(), "openIt");
            QTRY_VERIFY(body = scene.item("popBody"));
            const auto top = [&] { return body->isVisible() ? body->mapToScene(QPointF()).y() : 2000; };
            const auto in = places(top);
            QVERIFY2(in.last() < 918 - 200, print(in));
            QVERIFY2(between(in, 918, in.last()) >= 3, print(in));
            QMetaObject::invokeMethod(scene.window(), "closeIt");
            const auto out = places(top);
            QVERIFY2(between(out, in.last(), 918) >= 3, print(out));
        }
    }

    // The drawer slides both ways.
    void drawerSlidesBothWays()
    {
        const SteadyMotion steady;
        PhoneScene scene(kShell);
        QMetaObject::invokeMethod(scene.window(), "create");
        QTRY_VERIFY(scene.window()->property("ready").toBool());
        QMetaObject::invokeMethod(scene.window(), "toggle");
        QQuickItem *sidebar = nullptr;
        QTRY_VERIFY(sidebar = scene.item("sidebar"));
        const auto left = [&] { return sidebar->isVisible() ? sidebar->mapToScene(QPointF()).x() : -1000; };
        const auto in = places(left);
        QCOMPARE(in.last(), 0.0);
        QVERIFY2(between(in, -sidebar->width(), 0) >= 3, print(in));
        QMetaObject::invokeMethod(scene.window(), "toggle");
        const auto out = places(left);
        QVERIFY2(between(out, 0, -sidebar->width()) >= 3, print(out));
        QVERIFY(!scene.item("sidebar"));

        // By a click beside it (more than once), by choosing a page in it, and before it is all open.
        for (const char *way : {"outside", "outside", "page", "early"}) {
            QMetaObject::invokeMethod(scene.window(), "toggle");
            if (way == QByteArray("early")) {
                QTRY_VERIFY(left() > -sidebar->width() / 2);
                const qreal from = left();
                QMetaObject::invokeMethod(scene.window(), "toggle");
                const auto closing = places(left);
                QVERIFY2(between(closing, from, -sidebar->width()) >= 2, print(closing));
                continue;
            }
            QTRY_COMPARE(left(), 0.0);
            QTest::qWait(300);
            const QPoint at = way == QByteArray("page") ? PhoneScene::center(scene.item("dockIcon")).toPoint()
                                                        : QPoint(405, 600);
            QTest::mouseClick(scene.window(), Qt::LeftButton, {}, at);
            const auto closing = places(left);
            QVERIFY2(between(closing, 0, -sidebar->width()) >= 3, print(closing));
            QVERIFY(!scene.item("sidebar"));
        }
    }

    // Titles start clear of the navigation pill, on its middle line.
    void titlesClearThePill_data()
    {
        QTest::addColumn<QString>("page");
        QTest::addColumn<int>("width");
        for (const char *page : {"albums", "saved", "settings", "favorites"})
            for (int width : {500, 1280})
                QTest::addRow("%s %d", page, width) << QString(page) << width;
    }
    void titlesClearThePill()
    {
        QFETCH(QString, page);
        QFETCH(int, width);
        PhoneScene scene(kShell, {width, 900});
        QMetaObject::invokeMethod(scene.window(), "create");
        QTRY_VERIFY(scene.window()->property("ready").toBool());
        QMetaObject::invokeMethod(scene.window(), "go", Q_ARG(QVariant, page));
        QTRY_VERIFY(scene.item("pageTitle"));
        scene.settle();
        const QQuickItem *title = scene.item("pageTitle");
        const QQuickItem *pill = scene.item("navPill");
        QVERIFY(pill);
        QCOMPARE(title->mapToScene(QPointF()).x() - pill->mapToScene(QPointF(pill->width(), 0)).x(), 14.0);
        QTRY_VERIFY(qAbs(PhoneScene::center(title).y() - PhoneScene::center(pill).y()) <= 1);
        scene.shot("title-" + page);
    }

    // New search in the drawer: once the drawer has gone, the search field still has the keyboard.
    void newSearchKeepsTheKeyboard()
    {
        AppScene scene;
        scene.call("drawer", true);
        QTest::qWait(300);
        scene.tap(scene.item("newSearch"));
        QTest::qWait(500);
        QQuickItem *focus = scene.window()->activeFocusItem();
        QVERIFY(focus);
        QVERIFY2(focus->inherits("QQuickTextEdit"), focus->metaObject()->className());
        QVERIFY(scene.item("searchRow")->isAncestorOf(focus));
    }

    // G54: Search in the filters sheet leaves the field, as every other search does: the keyboard
    // doesn't come back over the results when the sheet has gone.
    void searchInTheSheetLeavesTheField()
    {
        AppScene scene;
        QQuickItem *row = scene.item("searchRow");
        QVERIFY(row);
        scene.tap(row->property("inputItem").value<QQuickItem *>());
        QTRY_VERIFY(row->property("fieldFocused").toBool());
        for (const char ch : QByteArray("cat"))
            QTest::keyClick(scene.window(), ch);
        QSignalSpy searches(row, SIGNAL(search(QString,QVariant)));
        QObject *sheet = row->findChild<QObject *>("filtersSheet");
        QVERIFY(sheet);
        scene.tap(scene.item("filterButton"));
        QTRY_VERIFY(sheet->property("opened").toBool());
        PhoneScene::settle();
        QQuickItem *search = button(scene, "Search");
        QVERIFY(search);
        QVERIFY(sheet->property("contentItem").value<QQuickItem *>()->isAncestorOf(search));
        scene.tap(search);
        QTRY_COMPARE(searches.count(), 1);
        QCOMPARE(searches[0][0].toString().trimmed(), "cat");
        QTRY_VERIFY(!sheet->property("visible").toBool());
        PhoneScene::settle();
        QVERIFY(!row->property("fieldFocused").toBool());
    }

    // Enter on an on-screen keyboard arrives as a typed line break, not as a key: it searches. Line
    // breaks in pasted text still become spaces.
    void screenKeyboardEnterSearches()
    {
        AppScene scene;
        QQuickItem *row = scene.item("searchRow");
        QVERIFY(QMetaObject::invokeMethod(row, "focusInput"));
        QQuickItem *input = scene.window()->activeFocusItem();
        QVERIFY(input && input->inherits("QQuickTextEdit"));
        QSignalSpy searches(row, SIGNAL(search(QString,QVariant)));
        QVERIFY(searches.isValid());
        const auto type = [&](const QString &preedit, const QString &commit) {
            QInputMethodEvent event(preedit, {});
            event.setCommitString(commit);
            QCoreApplication::sendEvent(input, &event);
        };
        type({}, "a\nb");
        QCOMPARE(input->property("text").toString(), "a b");
        QCOMPARE(searches.count(), 0);
        type(" cats", {});
        type({}, " cats");
        type({}, "\n");
        QCOMPARE(searches.count(), 1);
        QCOMPARE(searches[0][0].toString(), "a b cats");
        QCOMPARE(input->property("text").toString().trimmed(), "a b cats");
    }

    // Too narrow for the pill: the sidebar button is at the same spot left of every page's title,
    // and only there.
    void sidebarButtonLeadsTheTitle_data()
    {
        QTest::addColumn<QString>("page");
        for (const char *page : {"albums", "saved", "settings", "favorites"})
            QTest::addRow("%s", page) << QString(page);
    }
    void sidebarButtonLeadsTheTitle()
    {
        QFETCH(QString, page);
        PhoneScene scene(kShell, {411, 900});
        QMetaObject::invokeMethod(scene.window(), "create");
        QTRY_VERIFY(scene.window()->property("ready").toBool());
        QMetaObject::invokeMethod(scene.window(), "go", Q_ARG(QVariant, page));
        QTRY_VERIFY(scene.item("pageTitle"));
        scene.settle();
        QList<QQuickItem *> buttons;
        walk(scene.window()->contentItem(), [&](QQuickItem *item) {
            if (item->inherits("QQuickAbstractButton") && item->property("label").toString() == "Show sidebar")
                buttons << item;
        });
        QCOMPARE(buttons.size(), 1);
        const QQuickItem *title = scene.item("pageTitle");
        QTRY_COMPARE(buttons[0]->mapToScene(QPointF()), QPointF(12, 8));
        QCOMPARE(title->mapToScene(QPointF()).x(), 12.0 + 48 + 8);
        QTRY_VERIFY(qAbs(PhoneScene::center(title).y() - PhoneScene::center(buttons[0]).y()) <= 1);
        scene.shot("menu-" + page);
    }

    // An album's cover has the same room at its left as above and below it.
    void albumCoverPadsEvenly()
    {
        PhoneScene scene("AlbumRow { objectName: \"row\"; width: 300; label: \"Yuri\" }");
        QQuickItem *row = scene.item("row");
        QVERIFY(row);
        const auto *cover = row->property("coverItem").value<QQuickItem *>();
        const QPointF at = cover->mapToItem(row, QPointF());
        QVERIFY2(qAbs(at.x() - at.y()) <= 1, qPrintable(QString("%1 %2").arg(at.x()).arg(at.y())));
        QVERIFY(row->property("labelItem").value<QQuickItem *>()->x() >= at.x() + cover->width() + 8);
    }

    // The sidebar's dock: touch size, its label under a larger icon.
    void dockIsTouchSize()
    {
        for (int width : {411, 360}) {
            PhoneScene scene(kShell, {width, 800});
            QMetaObject::invokeMethod(scene.window(), "create");
            QTRY_VERIFY(scene.window()->property("ready").toBool());
            QMetaObject::invokeMethod(scene.window(), "toggle");
            QTRY_VERIFY(scene.item("dock"));
            QTest::qWait(300);
            int labels = 0;
            walk(scene.item("dock"), [&](QQuickItem *item) {
                if (QByteArray(item->metaObject()->className()).startsWith("DockButton"))
                    QVERIFY2(item->height() >= 48, qPrintable(describe(item)));
                if (item->objectName() == "dockIcon")
                    QVERIFY(item->width() >= 20);
                if (item->objectName() == "dockLabel") {
                    ++labels;
                    QVERIFY(item->width() <= item->parentItem()->parentItem()->width());
                }
            });
            QCOMPARE(labels, 4);
            scene.shot("drawer");
        }
    }

    // Buttons are drawn as 40 px pills in their 48 px touch area, their text in the middle.
    void buttonsArePills()
    {
        PhoneScene scene(R"(
            Column {
                PbButton { objectName: "wide"; width: 300; text: "Search"; variant: "primary" }
                IconButton { objectName: "round"; iconName: "play"; label: "Play" }
                PbTextField { objectName: "text"; width: 200; leadingIcon: "search" }
                PbComboBox { objectName: "choice"; model: ["One"] }
            })");
        for (const char *name : {"wide", "round", "text", "choice"}) {
            const QQuickItem *button = scene.item(name);
            const auto *fill = button->property("background").value<QQuickItem *>();
            QCOMPARE(button->height(), 48.0);
            QCOMPARE(fill->height(), 40.0);
            QCOMPARE(fill->y(), 4.0);
            QCOMPARE(fill->property("radius").toReal(), 20.0);
        }
        QQuickItem *text = nullptr;
        walk(scene.item("wide"), [&](QQuickItem *item) { if (item->inherits("QQuickText")) text = item; });
        QVERIFY(text);
        QVERIFY(qAbs(PhoneScene::center(text).x() - 150) <= 1);
        scene.resize({1000, 918});
        QCOMPARE(scene.item("wide")->property("background").value<QQuickItem *>()->property("radius").toReal(), 8.0);
        QCOMPARE(scene.item("round")->property("background").value<QQuickItem *>()->height(), 32.0);
    }

    void controlsAreTouchSize()
    {
        PhoneScene scene(kControls);
        QCOMPARE(smallTargets(scene.item("controls")), QString());
        // The icon keeps its place and what is drawn its size.
        QCOMPARE(scene.item("iconButton")->property("leftPadding").toReal(), 9.0);
        QCOMPARE(scene.item("switch")->property("indicator").value<QQuickItem *>()->height(), 20.0);
        QCOMPARE(scene.item("check")->property("indicator").value<QQuickItem *>()->height(), 18.0);
    }

    void controlsKeepDesktopSize()
    {
        PhoneScene scene(kControls, {1280, 800});
        const QHash<QString, qreal> heights{{"button", 34}, {"iconButton", 34}, {"field", 36},
                                            {"combo", 34}, {"switch", 28}, {"check", 28},
                                            {"slider", 24}, {"task", 24}};
        for (auto it = heights.begin(); it != heights.end(); ++it)
            QCOMPARE(scene.item(it.key())->height(), it.value());
        QCOMPARE(scene.item("iconButton")->property("leftPadding").toReal(), 9.0);
    }

    void collectionPagesFit()
    {
        const QString name = QString("An album with a long name ").repeated(4).left(80);
        for (int width : {411, 360}) {
            PhoneScene scene(kCollections, {width, 918});
            const auto made = runOn(*scene.backend().backend,
                                    &panbooru::backend::AlbumService::createAlbum, name);
            QVERIFY2(made.ok, qPrintable(made.message));
            QCOMPARE(outside(scene.window()->contentItem()), QString());
            QCOMPARE(smallTargets(scene.window()->contentItem()), QString());
            QVERIFY(titleWidth(scene, "Favorites") >= 120);
            scene.shot("favorites");
            scene.window()->setProperty("albumId", made.data.toObject().value("id").toString());
            QTRY_VERIFY(titleWidth(scene, name) > 0);
            QTest::qWait(100);
            QCOMPARE(outside(scene.window()->contentItem()), QString());
            QCOMPARE(smallTargets(scene.window()->contentItem()), QString());
            QVERIFY2(titleWidth(scene, name) >= 120, qPrintable(QString::number(titleWidth(scene, name))));
            scene.shot("album");
        }
    }

    void collectionSelectionBarFits_data()
    {
        QTest::addColumn<int>("width");
        QTest::addRow("411") << 411;
        QTest::addRow("360") << 360;
    }
    // G87: with a selection in Favorites, the bar's buttons stay inside it and the window, and it
    // says how many posts are selected.
    void collectionSelectionBarFits()
    {
        QFETCH(int, width);
        PhoneScene scene(kCollections, {width, 918});
        const QString item = makeItem(scene.backend(), "100", "a.jpg");
        const QString second = makeItem(scene.backend(), "101", "b.jpg");
        scene.backend().backend->db().runBlocking([&](QSqlDatabase &db) {
            panbooru::backend::OriginalStore::recordOriginal(db, item, "hash", "originals/a.jpg", "image/jpeg", 1);
            panbooru::backend::OriginalStore::recordOriginal(db, second, "hash2", "originals/b.jpg", "image/jpeg", 1);
        });
        emit scene.backend().backend->changed("items"); // the page may have loaded them as queued
        const auto tile = [&] {
            QQuickItem *hit = nullptr;
            walk(scene.window()->contentItem(), [&](QQuickItem *i) {
                if (i->property("postIndex").isValid() && i->property("postIndex").toInt() == 0)
                    hit = i;
            });
            return hit;
        };
        QTRY_VERIFY(tile());
        PhoneScene::settle();
        scene.hold(tile());
        QTRY_VERIFY(scene.item("selectionPill"));
        PhoneScene::settle();
        QQuickItem *pill = scene.item("selectionPill");
        scene.shot("selection");
        QStringList wrong{outside(scene.window()->contentItem()), overflowing(pill)};
        QQuickItem *count = nullptr;
        walk(pill, [&](QQuickItem *i) {
            if (i->inherits("QQuickText") && i->property("text").toString() == "1")
                count = i;
        });
        if (!count || count->width() < count->implicitWidth())
            wrong << QString("the count is %1 wide").arg(count ? count->width() : -1);
        wrong.removeAll(QString());
        QCOMPARE(wrong.join('\n'), QString());

        // Select all is in the More menu here.
        QVERIFY(!scene.item("selectAll"));
        scene.tap(button(scene, "More"));
        QTRY_VERIFY(label(scene, "Select all"));
        QTest::qWait(250);
        scene.tap(label(scene, "Select all"));
        QTRY_COMPARE(count->property("text").toString(), "2");
    }

    void holdOpensMenuOnly()
    {
        for (const char *name : {"card", "albumRow", "onlyRow"}) {
            PhoneScene scene(kRows);
            scene.hold(scene.item(name));
            PhoneScene::settle();
            QCOMPARE(scene.window()->property("log").toStringList(), QStringList{"menu"});
            QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
            scene.tap(scene.item(name));
            PhoneScene::settle();
            const QString log = scene.window()->property("log").toStringList().join(' ');
            QVERIFY2(log == "menu open", qPrintable(QString("%1: %2").arg(name, log)));
        }
        // By touch in a wide window too, for what cannot be dragged there.
        for (const char *name : {"card", "albumRow"}) {
            PhoneScene scene(kRows, {1280, 800});
            scene.hold(scene.item(name));
            PhoneScene::settle();
            QCOMPARE(scene.window()->property("log").toStringList(), QStringList{"menu"});
        }
    }

    /// The mouse has a right button for the menu: a long press of the left one is a click.
    void longMousePressOpensAlbum()
    {
        for (int width : {411, 1280}) {
            PhoneScene scene(kRows, {width, 800});
            const QPoint at = PhoneScene::center(scene.item("albumRow")).toPoint();
            QTest::mousePress(scene.window(), Qt::LeftButton, {}, at);
            QTest::qWait(QGuiApplication::styleHints()->mousePressAndHoldInterval() + 150);
            QTest::mouseRelease(scene.window(), Qt::LeftButton, {}, at);
            PhoneScene::settle();
            QCOMPARE(scene.window()->property("log").toStringList(), QStringList{"open"});
        }
    }

    void holdThenLiftOnViewRow()
    {
        PhoneScene scene(kRows);
        scene.hold(scene.item("navRow"));
        PhoneScene::settle();
        QCOMPARE(scene.window()->property("log").toStringList(), QStringList{"menu"});

        scene.window()->setProperty("log", QStringList());
        const QPointF at = PhoneScene::center(scene.item("navRow"));
        scene.press(at);
        QTest::qWait(QGuiApplication::styleHints()->mousePressAndHoldInterval() + 150);
        for (int y = 10; y <= 60; y += 10)
            scene.move(at + QPointF(0, y));
        scene.release(at + QPointF(0, 60));
        PhoneScene::settle();
        const QStringList log = scene.window()->property("log").toStringList();
        QVERIFY(log.contains("drag"));
        QVERIFY2(!log.contains("menu") && !log.contains("open"), qPrintable(log.join(' ')));
    }

    void rowsAreTouchSize()
    {
        for (int width : {411, 1280}) {
            PhoneScene scene(kRows, {width, 918});
            const bool compact = width < 700;
            for (const char *name : {"albumRow", "navRow"}) {
                QCOMPARE(scene.item(name)->height(), compact ? 48.0 : 33.0);
                bool cross = false;
                walk(scene.item(name), [&](QQuickItem *item) {
                    cross = cross || item->property("name").toString() == "x";
                });
                QCOMPARE(cross, compact);
            }
            scene.shot("rows");
        }
    }

    void libraryPagesFit_data()
    {
        QTest::addColumn<bool>("saved");
        QTest::addColumn<int>("width");
        QTest::newRow("albums 411") << false << 411;
        QTest::newRow("albums 360") << false << 360;
        QTest::newRow("saved 411") << true << 411;
        QTest::newRow("saved 360") << true << 360;
    }
    void libraryPagesFit()
    {
        QFETCH(bool, saved);
        QFETCH(int, width);
        PhoneScene scene(kLibrary, {width, 918});
        scene.window()->setProperty("saved", saved);
        QMetaObject::invokeMethod(scene.window(), "fill", Q_ARG(QVariant, 9));
        PhoneScene::settle();
        const QString name = saved ? "saved" : "albums";
        const auto fits = [&] {
            QCOMPARE(outside(scene.window()->contentItem()), QString());
            QCOMPARE(smallTargets(scene.window()->contentItem()), QString());
        };
        fits();
        scene.shot(name);

        // Two columns, equal margins, and the last card can be scrolled fully into sight.
        QVERIFY(cards(scene).size() >= 4);
        QSet<int> columns;
        for (const QQuickItem *card : cards(scene))
            columns << qRound(card->mapToScene({0, 0}).x());
        QCOMPARE(columns.size(), 2);
        scene.swipe({200, 800}, {200, 100}, 150);
        scene.swipe({200, 800}, {200, 100}, 150);
        QTest::qWait(600);
        qreal bottom = 0;
        for (const QQuickItem *card : cards(scene))
            bottom = std::max(bottom, card->mapToScene({0, card->height()}).y());
        QVERIFY2(bottom <= 918, qPrintable(QString::number(bottom)));

        // The menu's Select starts a selection, a tap adds to it.
        scene.hold(cards(scene).at(0));
        QTRY_VERIFY(label(scene, "Select"));
        QTest::qWait(250);
        QVERIFY(label(scene, "Select"));
        scene.tap(label(scene, "Select"));
        QTRY_COMPARE(scene.window()->property("selectedCount").toInt(), 1);
        QTest::qWait(300);
        scene.tap(cards(scene).at(1));
        QTRY_COMPARE(scene.window()->property("selectedCount").toInt(), 2);
        fits();
        QVERIFY(!button(scene, "Deselect all"));
        scene.shot(name + "-selecting");
        scene.tap(button(scene, saved ? "Delete saved searches" : "Delete albums"));
        QTRY_VERIFY(dialogBox(scene));
        QTest::qWait(200);
        fits();
        QCOMPARE(overflowing(dialogBox(scene)), QString());
        scene.shot(name + "-delete");
    }

    void albumTools()
    {
        PhoneScene scene(kLibrary);
        QMetaObject::invokeMethod(scene.window(), "fill", Q_ARG(QVariant, 3));
        PhoneScene::settle();
        scene.tap(button(scene, "More"));
        QTRY_VERIFY(label(scene, "Import download…"));
        QTRY_VERIFY(scene.window()->property("page").value<QObject *>());
        QTest::qWait(250);
        QVERIFY(scene.window()->property("page").value<QObject *>());
        scene.tap(QPointF(100, 800)); // closes the menu
        QTRY_VERIFY(!label(scene, "Import download…"));
        scene.tap(button(scene, "Create album"));
        QTRY_VERIFY(dialogBox(scene));
        QTest::qWait(200);
        QCOMPARE(overflowing(dialogBox(scene)), QString());
        QCOMPARE(smallTargets(scene.window()->contentItem()), QString());
    }

    void desktopLibraryUnchanged()
    {
        PhoneScene scene(kLibrary, {1280, 900});
        QMetaObject::invokeMethod(scene.window(), "fill", Q_ARG(QVariant, 9));
        PhoneScene::settle();
        QVERIFY(button(scene, "Import download…") && button(scene, "Create album"));
        QVERIFY(!button(scene, "More"));
        QCOMPARE(button(scene, "Create album")->height(), 34.0);
        QCOMPARE(cards(scene).at(0)->width(), std::floor((1280.0 - 52) / 6) - 10);
        QCOMPARE(cards(scene).at(0)->mapToScene({0, 0}).x(), 31.0);
    }

    void dialogsFit_data()
    {
        QTest::addColumn<QSize>("size");
        for (const char *name : {"cover", "import", "download"}) {
            QTest::addRow("%s 360", name) << QSize(360, 800);
            QTest::addRow("%s short", name) << QSize(360, 520);
        }
    }
    void dialogsFit()
    {
        QFETCH(QSize, size);
        const QString name = QString(QTest::currentDataTag()).section(' ', 0, 0);
        PhoneScene scene(kLibrary, size);
        QMetaObject::invokeMethod(scene.window(), "dialog", Q_ARG(QVariant, name));
        QTRY_VERIFY(dialogBox(scene));
        QTest::qWait(250);
        QCOMPARE(overflowing(dialogBox(scene)), QString());
        QCOMPARE(smallTargets(dialogBox(scene)), QString());
        // Taller than the window, its body scrolls and the buttons stay in sight.
        QQuickItem *cancel = button(scene, "Cancel");
        QVERIFY(cancel);
        QVERIFY2(cancel->mapToScene({0, cancel->height()}).y() <= size.height() - 16, qPrintable(describe(cancel)));
        QVERIFY(dialogBox(scene)->mapToScene({0, 0}).y() >= 0);
        scene.shot("dialog-" + QString(QTest::currentDataTag()).replace(' ', '-'));
    }

    void restOfAppFits_data()
    {
        QTest::addColumn<int>("width");
        QTest::newRow("411") << 411;
        QTest::newRow("360") << 360;
    }
    void restOfAppFits()
    {
        QFETCH(int, width);
        const auto fits = [](AppScene &scene, const char *shot) {
            QTest::qWait(400);
            scene.shot(shot);
            QCOMPARE(outside(scene.root()), QString());
            QCOMPARE(smallTargets(scene.root()), QString());
        };
        {
            AppScene scene({width, 918});
            fits(scene, "explore");
            scene.tap(scene.item("filterButton"));
            fits(scene, "filters");
            QVERIFY(label(scene, "Rating"));
        }
        {
            AppScene scene({width, 918});
            scene.call("drawer", true);
            QVERIFY(scene.item("newSearch"));
            fits(scene, "drawer");
        }
        {
            AppScene scene({width, 918});
            scene.call("pick");
            QTRY_VERIFY(scene.item("pickerCreate") || scene.item("pickerFind"));
            fits(scene, "picker");
        }
        {
            AppScene scene({width, 918});
            scene.call("tasks");
            QTRY_VERIFY(scene.item("taskList"));
            fits(scene, "tasks");
        }
        {
            AppScene scene({width, 918});
            scene.call("toast");
            QTest::qWait(400);
            QTRY_VERIFY(scene.item("toastAction"));
            fits(scene, "toast");
        }
        {
            AppScene scene({width, 918});
            scene.call("workspaces");
            QTRY_VERIFY(scene.item("rowText"));
            fits(scene, "workspaces");
        }
    }

    /// Controls that are no Qt Quick control: a finger 9 px beside what is drawn still hits them.
    void smallControlsTakeTouches()
    {
        AppScene scene;
        scene.call("toast");
        QTRY_VERIFY(scene.item("toastAction"));
        QTest::qWait(400);
        const QQuickItem *action = scene.item("toastAction");
        scene.tap(action->mapToScene({action->width() / 2, -9}));
        QTRY_VERIFY(scene.window()->property("toastRan").toBool());
        scene.call("drawer", true);
        QCOMPARE(scene.item("newSearch")->height(), 48.0);
        const QQuickItem *chip = scene.item("workspaceChip");
        QVERIFY(chip);
        scene.tap(chip->mapToScene({chip->width() / 2, -9}));
        QTRY_VERIFY(scene.item("rowText")); // the workspace picker
    }

    void insetsAreClear()
    {
        AppScene scene;
        QVERIFY(!underInsets(scene.root()).isEmpty()); // without them something is up there
        scene.call("inset");
        for (const char *page : {"explore", "favorites", "albums", "saved", "settings"}) {
            scene.call("go", page);
            QVERIFY2(underInsets(scene.root()).isEmpty(), qPrintable(QString("%1: %2").arg(page, underInsets(scene.root()))));
        }
        scene.call("go", "explore");
        scene.tap(scene.item("filterButton"));
        QTest::qWait(400);
        QCOMPARE(underInsets(scene.root()), QString());
        AppScene drawer;
        drawer.call("inset");
        drawer.call("drawer", true);
        QCOMPARE(underInsets(drawer.root(), {"dock", "newSearch"}), QString());
    }

    // G75: in the album picker Enter acts on the album the arrow keys chose. Pressed twice it does
    // not put the post in a second album.
    void enterTwiceLeavesTheOtherAlbums()
    {
        PickerScene scene(4, {1280, 900});
        for (int i = 0; i < 3; ++i)
            QTest::keyClick(scene.window(), Qt::Key_Down);
        const int row = scene.picker()->property("highlighted").toInt();
        QCOMPARE(row, 2);
        const QString chosen = scene.rowName(row);
        QTest::keyClick(scene.window(), Qt::Key_Return);
        QTRY_COMPARE(scene.albumsWithPost(), QStringList{chosen});
        QTRY_VERIFY(scene.saved());
        QCOMPARE(scene.rowName(0), chosen);
        QTest::keyClick(scene.window(), Qt::Key_Return);
        QTRY_VERIFY(scene.saved());
        QStringList others = scene.albumsWithPost();
        others.removeAll(chosen);
        QCOMPARE(others, QStringList());
    }

    // G75: a pointer resting over the list does not take the highlight from the keys when the rows
    // move under it. Moved, it does.
    void restingPointerLeavesTheKeysChoice()
    {
        PickerScene scene(6, {1280, 900});
        QTest::mouseMove(scene.window(), PhoneScene::center(label(scene, scene.rowName(4))).toPoint());
        QTRY_COMPARE(scene.picker()->property("highlighted").toInt(), 4);
        QTest::keyClick(scene.window(), Qt::Key_Up);
        const int row = scene.picker()->property("highlighted").toInt();
        QCOMPARE(row, 3);
        const QString chosen = scene.rowName(row);
        QTest::keyClick(scene.window(), Qt::Key_Return);
        QTRY_COMPARE(scene.albumsWithPost(), QStringList{chosen});
        QTRY_VERIFY(scene.saved());
        QTRY_COMPARE(scene.rowName(scene.picker()->property("highlighted").toInt()), chosen);
        QTest::qWait(100);
        QCOMPARE(scene.rowName(scene.picker()->property("highlighted").toInt()), chosen);
        QTest::mouseMove(scene.window(), PhoneScene::center(label(scene, scene.rowName(4))).toPoint());
        QTRY_COMPARE(scene.picker()->property("highlighted").toInt(), 4);
    }

    // G75: the same for a row that the pointer highlighted: Enter follows its album too.
    void enterTwiceOnThePointersRow()
    {
        PickerScene scene(6, {1280, 900});
        QTest::mouseMove(scene.window(), PhoneScene::center(label(scene, scene.rowName(3))).toPoint());
        QTRY_COMPARE(scene.picker()->property("highlighted").toInt(), 3);
        const QString chosen = scene.rowName(3);
        QTest::keyClick(scene.window(), Qt::Key_Return);
        QTRY_COMPARE(scene.albumsWithPost(), QStringList{chosen});
        QTRY_VERIFY(scene.saved());
        QTRY_COMPARE(scene.rowName(scene.picker()->property("highlighted").toInt()), chosen);
        QTest::qWait(100);
        QCOMPARE(scene.rowName(scene.picker()->property("highlighted").toInt()), chosen);
        QTest::keyClick(scene.window(), Qt::Key_Return);
        QTRY_VERIFY(scene.saved());
        QTRY_COMPARE(scene.albumsWithPost(), QStringList());
    }

    // G76: after the arrow keys chose a row and the wheel scrolled on, a click leaves the list where
    // it is, and so does a click far down a long list.
    void clickingAnAlbumMovesNoOtherRow_data()
    {
        QTest::addColumn<int>("count");
        QTest::addColumn<int>("contentY");
        QTest::addColumn<bool>("keys");
        QTest::addColumn<bool>("target");
        QTest::newRow("after the keys") << 40 << 720 << true << false;
        QTest::newRow("quick add, after the keys") << 40 << 720 << true << true;
        QTest::newRow("250 albums") << 250 << 2510 << false << false;
        QTest::newRow("250 albums, far down") << 250 << 6010 << false << false;
        QTest::newRow("250 albums, the end") << 250 << 250 * 28 - 320 << false << false;
    }
    void clickingAnAlbumMovesNoOtherRow()
    {
        QFETCH(int, count);
        QFETCH(int, contentY);
        QFETCH(bool, keys);
        QFETCH(bool, target);
        PickerScene scene(count, {1280, 900});
        QQuickItem *list = scene.list();
        QVERIFY(list);
        const QPoint at = list->mapToScene({target ? list->width() - 12 : 60, 160}).toPoint();
        QTest::mouseMove(scene.window(), at);
        if (keys)
            QTest::keyClick(scene.window(), Qt::Key_Down);
        list->setProperty("contentY", contentY);
        QTest::qWait(50);
        const auto top = [&](const QString &name) {
            const QQuickItem *text = label(scene, name);
            return text ? list->mapFromScene(PhoneScene::center(text)).y() : -1000;
        };
        int row = -1;
        for (int i = 0; i < count && row < 0; ++i)
            if (qAbs(top(scene.rowName(i)) - 160) <= 14)
                row = i;
        QVERIFY(row > 2);
        const QString chosen = scene.rowName(row), before = scene.rowName(row - 2),
                      next = scene.rowName(row + 1);
        const qreal beforeAt = top(before), nextAt = top(next);
        QTest::mouseClick(scene.window(), Qt::LeftButton, {}, at);
        const auto stays = [&] {
            // The rows below close the gap, or those above make room for the row and the line.
            return qAbs(top(before) - beforeAt) <= 38 && qAbs(top(next) - nextAt) <= 38;
        };
        QTRY_COMPARE(scene.albumsWithPost(), QStringList{chosen});
        QTRY_VERIFY(scene.saved());
        QTest::qWait(50);
        QVERIFY2(stays(), qPrintable(QString("%1 to %2").arg(nextAt).arg(top(next))));
        // Another one, now that the line is there, and back up to the first.
        QTest::mouseClick(scene.window(), Qt::LeftButton, {}, at);
        QTRY_COMPARE(scene.albumsWithPost().size(), 2);
        QTRY_VERIFY(scene.saved());
        QVERIFY(qAbs(top(before) - beforeAt) <= 2 * 28 + 9 + 1); // both, at the list's end
        QMetaObject::invokeMethod(list, "positionViewAtBeginning");
        QTRY_VERIFY(label(scene, chosen));
        QTest::qWait(50);
        QVERIFY(label(scene, chosen));
    }

    // G76: the picker stays open to choose several albums; choosing one far down the list leaves
    // the list where it is.
    void choosingAnAlbumKeepsThePickersPlace()
    {
        PickerScene scene(40, {1280, 900});
        QQuickItem *list = scene.list();
        QVERIFY(list);
        list->setProperty("contentY", 600);
        QTest::qWait(50);
        const int row = 25;
        const QString chosen = scene.rowName(row), next = scene.rowName(row + 1);
        const auto inSight = [&](const QString &name) {
            const QQuickItem *text = label(scene, name);
            return text && list->mapRectToScene(list->boundingRect()).contains(PhoneScene::center(text));
        };
        QVERIFY(inSight(chosen) && inSight(next));
        QTest::mouseClick(scene.window(), Qt::LeftButton, {},
                          PhoneScene::center(label(scene, chosen)).toPoint());
        QTRY_COMPARE(scene.albumsWithPost(), QStringList{chosen});
        QTRY_VERIFY(scene.saved());
        QTRY_VERIFY(inSight(next));
        QTest::qWait(50);
        QVERIFY2(inSight(next), qPrintable(QString("the list went from 600 to %1")
                                               .arg(list->property("contentY").toReal())));
    }

    // G77: in the album picker on a phone a tap does what the row shows. Its quick add button
    // takes a tap only where it is drawn.
    void pickerHasNoHiddenButton()
    {
        PickerScene scene(3, PhoneScene::pixel);
        const QString name = scene.rowName(1);
        QQuickItem *row = nullptr;
        walk(scene.root(), [&](QQuickItem *item) {
            if (item->objectName() == "pickerRow" && item->property("text").toString() == name)
                row = item;
        });
        QVERIFY(row);
        const QPointF at = row->mapToScene({row->width() - 12, row->height() / 2});
        bool drawn = false;
        walk(scene.root(), [&](QQuickItem *item) { // nothing with opacity 0
            drawn = drawn || (item->objectName() == "pickerTarget"
                              && item->mapRectToScene(item->boundingRect()).contains(at));
        });
        scene.tap(at);
        QTRY_COMPARE(scene.albumsWithPost(), QStringList{name});
        QTRY_VERIFY(scene.saved());
        QVERIFY2(drawn || scene.window()->property("quickAlbum").toString().isEmpty(),
                 "a tap on the empty end of a row set the quick add album");
    }

    // G77: phone-layout.md, "48 logical pixels for anything tappable".
    void pickerRowsAreTouchSize()
    {
        PickerScene scene(3, PhoneScene::pixel);
        scene.shot("album-picker");
        QCOMPARE(smallTargets(scene.root()), QString());
    }

    // G78: Android's Back closes an open menu or dialog first, also with the phone held sideways,
    // where the window is wide enough for the desktop layout.
    // The desktop's mouse Back button does the same.
    void backClosesTheTopLayerSideways_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<bool>("dialog");
        QTest::addColumn<bool>("desktop");
        QTest::newRow("menu upright") << PhoneScene::pixel << false << false;
        QTest::newRow("dialog upright") << PhoneScene::pixel << true << false;
        QTest::newRow("menu sideways") << PhoneScene::pixel.transposed() << false << false;
        QTest::newRow("dialog sideways") << PhoneScene::pixel.transposed() << true << false;
        QTest::newRow("menu desktop") << QSize(1200, 800) << false << true;
        QTest::newRow("dialog desktop") << QSize(1200, 800) << true << true;
    }
    void backClosesTheTopLayerSideways()
    {
        QFETCH(QSize, size);
        QFETCH(bool, dialog);
        QFETCH(bool, desktop);
        AppScene scene(size);
        scene.call("setAndroid", !desktop);
        const auto made = runOn(*scene.backend().backend,
                                &panbooru::backend::AlbumService::createAlbum, QString("Cats"));
        QVERIFY2(made.ok, qPrintable(made.message));
        scene.call("go", "albums");
        QQuickItem *card = nullptr;
        const auto findCard = [&] {
            card = nullptr;
            walk(scene.root(), [&](QQuickItem *item) {
                if (QByteArray(item->metaObject()->className()).startsWith("CollectionCard"))
                    card = item;
            });
            return card != nullptr;
        };
        QTRY_VERIFY(findCard());
        if (desktop)
            QTest::mouseClick(scene.window(), Qt::RightButton, {},
                              card->mapToScene(QPointF(card->width() / 2, 40)).toPoint());
        else
            scene.hold(card);
        QTRY_VERIFY(label(scene, "Delete"));
        QTest::qWait(300);
        if (dialog) {
            if (desktop)
                QTest::mouseClick(scene.window(), Qt::LeftButton, {},
                                  label(scene, "Delete")->mapToScene(QPointF(5, 5)).toPoint());
            else
                scene.tap(label(scene, "Delete"));
            QTRY_VERIFY(label(scene, "Delete this album?"));
            QTest::qWait(300);
        }
        const QString top = dialog ? "Delete this album?" : "Delete";
        if (desktop)
            QTest::mouseClick(scene.window(), Qt::BackButton, {}, {600, 400});
        else
            QTest::keyClick(scene.window(), Qt::Key_Back);
        QTest::qWait(300);
        QVERIFY2(findCard(), "Back left the page");
        QTRY_VERIFY2_WITH_TIMEOUT(!label(scene, top), "Back left it open", 2000);
    }

    // G139: Back closes a dialog of the workspace picker too, and leaves the picker.
    void backClosesTheWorkspacePickersDialog()
    {
        AppScene scene;
        scene.call("setAndroid", true);
        scene.call("workspaces");
        QTRY_VERIFY(label(scene, "Choose a workspace"));
        scene.tap(button(scene, "New workspace"));
        QTRY_VERIFY(button(scene, "Create"));
        QTest::qWait(300); // until it takes keys
        // Whether the app took the key: otherwise Android sends the app to the background.
        const auto taken = [&](QEvent::Type type) {
            QKeyEvent event(type, Qt::Key_Back, Qt::NoModifier);
            QCoreApplication::sendEvent(scene.window(), &event);
            return event.isAccepted();
        };
        QVERIFY(taken(QEvent::KeyPress));
        QVERIFY(taken(QEvent::KeyRelease));
        QTRY_VERIFY2_WITH_TIMEOUT(!button(scene, "Create"), "Back left the dialog open", 2000);
        QVERIFY(label(scene, "Choose a workspace"));
        QVERIFY(!scene.window()->property("ready").toBool());
        // The picker itself stays, and Back is left to Android.
        QVERIFY(!taken(QEvent::KeyPress));
        QVERIFY(!taken(QEvent::KeyRelease));
        QTest::qWait(300);
        QVERIFY(label(scene, "Choose a workspace"));
        QVERIFY(!scene.window()->property("ready").toBool());
    }

    // G142: Back closes the open list of a select box, not what the box stands on.
    void backClosesASelectBoxFirst_data()
    {
        QTest::addColumn<bool>("dialog");
        QTest::newRow("in a Settings section") << false;
        QTest::newRow("in a dialog") << true;
    }
    void backClosesASelectBoxFirst()
    {
        QFETCH(bool, dialog);
        AppScene scene;
        scene.call("setAndroid", true);
        if (dialog) {
            scene.call("importDownload");
        } else {
            scene.call("go", "settings");
            QTRY_VERIFY(label(scene, "Viewer"));
            scene.tap(label(scene, "Viewer"));
        }
        const QString under = dialog ? "Import “Cats”" : "Viewer image size";
        QTRY_VERIFY(label(scene, under));
        QTest::qWait(300);
        QQuickItem *box = nullptr;
        walk(dialog ? dialogBox(scene) : scene.root(), [&](QQuickItem *item) {
            if (item->inherits("QQuickComboBox"))
                box = item;
        });
        QVERIFY(box);
        const auto *list = box->property("popup").value<QObject *>();
        scene.tap(box);
        QTRY_VERIFY(list->property("opened").toBool());
        QTest::keyClick(scene.window(), Qt::Key_Back);
        QTRY_VERIFY_WITH_TIMEOUT(!list->property("visible").toBool(), 2000);
        QTest::qWait(300);
        QVERIFY2(label(scene, under), "Back closed what is under the list");
        // The next Back closes that.
        QTest::keyClick(scene.window(), Qt::Key_Back);
        QTRY_VERIFY(!label(scene, under));
    }
};

QTEST_MAIN(TstPhoneLayout)
#include "tst_phonelayout.moc"
