#include "apibridge.h"
#include "appcontext.h"
#include "librarytestutil.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>

#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// Hiding and showing the sidebar in the real AppShell (offscreen).
class TstSidebarSlide : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase()
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
    }

    void slidesAtItsFullWidth()
    {
        QTest::failOnWarning(QRegularExpression("Error:|Binding loop|Unable to assign"));
        TestBackend tb;
        ApiBridge bridge(tb.backend.get());
        panbooru::app::AppContext context(tb.backend.get(), &bridge);
        QQmlEngine engine;
        panbooru::app::AppContext::attach(&engine, &context);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import Panbooru
Window {
    id: window
    width: 1000; height: 700; visible: true
    property bool forceReduced: false
    readonly property bool reduced: Motion.reduced
    readonly property bool ready: Workspace.phase === "ready"
    onForceReducedChanged: Motion.forceReduced = forceReduced
    Component.onCompleted: { Shell.window = window; Router.go("settings"); }
    function create() { Workspace.createWorkspace("Test", true); }
    function toggle() { Shell.toggleSidebar(); }
    function setSidebarWidth(w) { Prefs.sidebarWidth = w; }
    AppShell { anchors.fill: parent }
}
)", QUrl::fromLocalFile(m_settingsDir.filePath("test.qml")));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root.get())));
        QVERIFY(QMetaObject::invokeMethod(root.get(), "create"));
        QTRY_VERIFY(root->property("ready").toBool());

        auto *slot = root->findChild<QQuickItem *>("sidebarSlot");
        auto *sidebar = root->findChild<QQuickItem *>("sidebar");
        QVERIFY(slot && sidebar);
        const auto open = [slot] { return slot->property("open").toReal(); };
        const auto toggle = [&root] { QMetaObject::invokeMethod(root.get(), "toggle"); };
        const auto setWidth = [&root](int w) {
            QMetaObject::invokeMethod(root.get(), "setSidebarWidth", Q_ARG(QVariant, w));
        };

        // At rest, also right after launch: no slide in. A new width is taken at once.
        QCOMPARE(open(), 1.0);
        QTRY_COMPARE(slot->width(), 246.0);
        QCOMPARE(sidebar->x(), 0.0);
        setWidth(300);
        QCOMPARE(open(), 1.0);
        QCOMPARE(sidebar->x(), 0.0);
        QCOMPARE(sidebar->width(), 300.0);
        QTRY_COMPARE(slot->width(), 300.0);

        if (!root->property("reduced").toBool()) { // the system's setting
            // Closing: it leaves at its full width, the slot narrows with it.
            // (Tried again when a busy machine left no frame on the way.)
            for (int i = 0; i < 5 && (open() == 0 || open() == 1); ++i) {
                if (open() == 0) {
                    toggle();
                    QTRY_COMPARE(open(), 1.0);
                }
                toggle();
                QCOMPARE(open(), 1.0);
                QTRY_VERIFY(open() < 1);
            }
            QVERIFY(open() > 0);
            QVERIFY(sidebar->isVisible());
            QCOMPARE(sidebar->width(), 300.0);
            QCOMPARE(sidebar->x(), qRound(300 * open()) - 300.0);
            // Turned round on the way, it goes back from where it is.
            const qreal at = open();
            toggle();
            QVERIFY(qAbs(open() - at) < 0.001);
            QTRY_COMPARE(open(), 1.0);
            toggle();
            QTRY_COMPARE(open(), 0.0);
            QVERIFY(!sidebar->isVisible());
            toggle();
            QTRY_COMPARE(open(), 1.0);
            QVERIFY(sidebar->isVisible());
        }

        // Reduced motion: at once.
        root->setProperty("forceReduced", true);
        toggle();
        QTRY_COMPARE_WITH_TIMEOUT(open(), 0.0, 50);
        QVERIFY(!sidebar->isVisible());
        toggle();
        QTRY_COMPARE_WITH_TIMEOUT(open(), 1.0, 50);
        root->setProperty("forceReduced", false);

        // Compact: it fills the drawer; back in a wide window it is in its place again.
        root->setProperty("width", 600);
        QTRY_VERIFY(sidebar->parentItem() != slot);
        QCOMPARE(sidebar->x(), 0.0);
        QTRY_COMPARE(sidebar->width(), sidebar->parentItem()->width());
        root->setProperty("width", 1000);
        QTRY_COMPARE(sidebar->parentItem(), slot);
        QCOMPARE(sidebar->x(), 0.0);
        QCOMPARE(sidebar->width(), 300.0);
    }
};

QTEST_MAIN(TstSidebarSlide)
#include "tst_sidebarslide.moc"
