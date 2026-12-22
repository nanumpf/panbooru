// The compact (phone) layout of the shared controls and the library pages, with the real QML
// module at a phone's window size (docs/superpowers/specs/2026-12-22-phone-screens-design.md).

#include "phonescene.h"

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
}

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
};

QTEST_MAIN(TstPhoneLayout)
#include "tst_phonelayout.moc"
