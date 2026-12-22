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
};

QTEST_MAIN(TstPhoneLayout)
#include "tst_phonelayout.moc"
