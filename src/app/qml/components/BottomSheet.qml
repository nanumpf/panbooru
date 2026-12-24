import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Full-width sheet that slides up from the bottom of the window (phone layout). At most 85% of
// the window high; its content scrolls past that. Closes on a scrim tap, on dragging the handle
// down, on Escape and on Android Back (through Layers). Stays above the on-screen keyboard.
//
//   BottomSheet { id: sheet; title: qsTr("Filters"); ColumnLayout { ... } }   sheet.open()
Popup {
    id: root

    default property alias content: body.data
    property string title

    readonly property real _ow: parent ? parent.width : 0
    readonly property real _oh: parent ? parent.height : 0
    readonly property real _keyboard: Shell.keyboardHeight
    // The overlay's safe area: the sheet's own depends on its geometry (a binding loop).
    readonly property real _bottomInset: _keyboard > 0 || !parent ? 0 : parent.SafeArea.margins.bottom

    parent: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.CloseOnPressOutside | Popup.CloseOnEscape
    padding: 0
    bottomPadding: _bottomInset
    x: 0
    width: _ow
    height: Math.min(implicitHeight, _oh * 0.85 - _keyboard)
    // How far it is up, 0 to 1. The transitions move this and not `y`, whose binding they would
    // leave at the window's bottom edge after the first close.
    property real slide: 0
    y: _oh - (height + _keyboard) * slide + handle.offset

    onAboutToShow: {
        flick.contentY = 0;
        handle.offset = 0;
    }
    onOpened: Layers.push(root, () => root.close())
    onClosed: Layers.remove(root)

    Overlay.modal: Rectangle {
        color: Theme.scrim
        Behavior on opacity { Slide {} }
    }

    // As the sidebar slides (AppShell).
    component Slide: NumberAnimation {
        duration: Motion.reduced ? 0 : 200
        easing.type: Easing.OutCubic
    }
    enter: Transition { Slide { target: root; property: "slide"; from: 0; to: 1 } }
    exit: Transition { Slide { target: root; property: "slide"; to: 0 } }

    background: Rectangle {
        color: Theme.popupBg
        radius: 16
        // Square off the bottom corners.
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: parent.radius
            color: parent.color
        }
    }

    contentItem: ColumnLayout {
        spacing: 0

        SheetHandle {
            id: handle
            Layout.alignment: Qt.AlignHCenter
            onDismissed: root.close()
        }

        Text {
            textFormat: Text.PlainText
            visible: root.title !== ""
            Layout.fillWidth: true
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            Layout.bottomMargin: 8
            text: root.title
            color: Theme.text
            font.pixelSize: 17
            font.weight: Font.Medium
            font.family: Theme.fontFamily
            elide: Text.ElideRight
            Accessible.role: Accessible.Heading
        }

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: contentHeight
            contentWidth: width
            contentHeight: body.childrenRect.height + 16
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Item {
                id: body
                x: 16
                width: flick.width - 32
                height: childrenRect.height
            }
        }
    }
}
