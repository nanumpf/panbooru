// The compact (phone) layout of the shared controls and the library pages, with the real QML
// module at a phone's window size (docs/superpowers/specs/2026-12-22-phone-screens-design.md).

#include "phonescene.h"

#include "backend/library/albumservice.h"

#include <QQmlExtensionPlugin>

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
};

QTEST_MAIN(TstPhoneLayout)
#include "tst_phonelayout.moc"
