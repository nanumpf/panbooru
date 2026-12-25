#include "startupnotice.h"

#include <QCoreApplication>
#include <QDebug>
#include <QQmlApplicationEngine>
#include <QTimer>

namespace panbooru::app
{
namespace
{
const char *const kNativeDialog = R"(
import Qt.labs.platform
MessageDialog {
    property bool dismissed: false
    buttons: MessageDialog.Ok
    onAccepted: { dismissed = true; Qt.quit() }
    onRejected: { dismissed = true; Qt.quit() }
}
)";

// The app's own components need the backend (Shell, Theme), so the colors of Theme.qml's dialogs
// are repeated here.
const char *const kWindow = R"(
import QtQuick
import QtQuick.Controls.Basic
Window {
    id: root
    property string text
    property string informativeText
    objectName: "startupNotice"
    title: "Panbooru"
    flags: Qt.Dialog
    color: "#191e28"
    width: 440
    height: content.implicitHeight + 48
    visible: true
    onClosing: Qt.quit()
    Shortcut { sequences: ["Return", "Enter", "Escape"]; onActivated: Qt.quit() }
    Column {
        id: content
        x: 24
        y: 24
        width: root.width - 48
        spacing: 12
        Text {
            objectName: "noticeText"
            width: parent.width
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: root.text
            color: "#dddde3"
            font.pixelSize: 15
            font.bold: true
        }
        Text {
            objectName: "noticeDetails"
            width: parent.width
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: root.informativeText
            color: "#dddde3"
            font.pixelSize: 13
        }
        Button {
            id: ok
            objectName: "noticeOk"
            anchors.right: parent.right
            width: 88
            height: 32
            text: "OK"
            font.pixelSize: 13
            focus: true
            onClicked: Qt.quit()
            background: Rectangle {
                radius: 8
                color: ok.hovered || ok.down ? "#d3ddee" : "#c4d0e4"
            }
            contentItem: Text {
                text: ok.text
                font: ok.font
                color: "#182032"
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
    }
}
)";
} // namespace

void showStartupNotice(const QString &text, const QString &details)
{
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{"text", text}, {"informativeText", details}});
    // Once the event loop runs, which the dialog and quitting need.
    QTimer::singleShot(0, &engine, [&engine, text] {
        engine.loadData(QByteArray(kNativeDialog));
        bool shown = false;
        if (QObject *dialog = engine.rootObjects().value(0)) {
            QMetaObject::invokeMethod(dialog, "open");
            // Without a native dialog, open() does nothing.
            shown = dialog->property("visible").toBool() || dialog->property("dismissed").toBool();
        }
        if (!shown) {
            const qsizetype before = engine.rootObjects().size();
            engine.loadData(QByteArray(kWindow));
            shown = engine.rootObjects().size() > before;
        }
        if (shown)
            qInfo().noquote() << "Showing the message:" << text;
        else
            QCoreApplication::exit(1);
    });
    QCoreApplication::exec();
}

} // namespace panbooru::app
