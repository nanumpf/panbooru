import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Modal dialog frame: title, body slot, right-aligned buttons. Closes on Escape or Cancel and
// ignores outside clicks (UI Decisions section 12). Put the body as a single child.
Popup {
    id: root

    default property alias body: bodyHolder.data
    property string title
    property string confirmText: qsTr("OK")
    property string cancelText: qsTr("Cancel")
    property bool danger: false
    property bool confirmEnabled: true
    property bool showCancel: true
    property real dialogWidth: 440
    property Item opener: null
    property Item initialFocus: null
    readonly property alias confirmButton: confirmBtn
    readonly property alias cancelButton: cancelBtn

    // With manualConfirm the confirm button only emits confirmRequested(); call accept() yourself.
    property bool manualConfirm: false
    signal confirmRequested()
    signal accepted()
    signal rejected()

    parent: Overlay.overlay
    // Centered in the space above the on-screen keyboard, if one is up.
    readonly property real _oh: parent ? parent.height : 0
    x: ((parent ? parent.width : 0) - width) / 2
    y: Math.max(parent ? parent.SafeArea.margins.top : 0, (_oh - Shell.keyboardHeight - height) / 2)
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    padding: 26
    // Phone layout: the window width minus 32.
    width: Shell.compact ? (parent ? parent.width : dialogWidth) - 32
                         : Math.min(dialogWidth, (parent ? parent.width : dialogWidth) - 40)
    // There it is never taller than the window: the body scrolls, the buttons stay in sight.
    height: Shell.compact ? Math.min(implicitHeight, _room - 32) : implicitHeight
    readonly property real _room: parent ? _oh - Shell.keyboardHeight - parent.SafeArea.margins.top
                                           - parent.SafeArea.margins.bottom : 0
    property bool _accepted: false

    function accept() {
        if (!confirmEnabled)
            return;
        _accepted = true;
        close();
    }
    function reject() {
        _accepted = false;
        close();
    }

    onOpened: {
        (initialFocus ? initialFocus : danger ? cancelBtn : confirmBtn).forceActiveFocus();
        Layers.push(root, () => root.reject()); // Android Back, the mouse's Back button
    }

    // A page that goes away with it open sends no `closed`.
    Component.onDestruction: Layers.remove(root)

    onClosed: {
        Layers.remove(root);
        if (_accepted)
            accepted();
        else
            rejected();
        _accepted = false;
        if (opener && opener.visible)
            opener.forceActiveFocus(Qt.OtherFocusReason);
    }

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.popoverMs }
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.popoverMs; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: Theme.popoverMs * 0.6 }
    }

    Overlay.modal: Rectangle { color: Theme.scrim }

    background: PopupSurface {
        radius: Theme.radiusDialog
        color: Theme.dialogBg
        border.color: Theme.dialogBorder
        shadowStrength: 0.6
    }

    contentItem: FocusScope {
        implicitHeight: column.implicitHeight
        Keys.onEscapePressed: event => { event.accepted = true; root.reject(); }

        ColumnLayout {
            id: column
            anchors.fill: parent
            spacing: 0

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: root.title
                color: "#e4e8f0"
                font.pixelSize: 19
                font.weight: Font.Medium
                font.family: Theme.fontFamily
                wrapMode: Text.Wrap
                Accessible.role: Accessible.Heading
            }

            Flickable {
                id: bodyFlick
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 16
                Layout.minimumHeight: 0
                implicitHeight: bodyHolder.height
                visible: bodyHolder.children.length > 0
                contentWidth: width
                contentHeight: bodyHolder.height
                interactive: contentHeight > height + 1
                clip: interactive
                boundsBehavior: Flickable.StopAtBounds
                Item {
                    id: bodyHolder
                    width: bodyFlick.width
                    height: childrenRect.height
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 24
                spacing: 8
                Item { Layout.fillWidth: true }
                PbButton {
                    id: cancelBtn
                    visible: root.showCancel
                    text: root.cancelText
                    onClicked: root.reject()
                }
                PbButton {
                    id: confirmBtn
                    text: root.confirmText
                    variant: root.danger ? "danger" : "primary"
                    enabled: root.confirmEnabled
                    onClicked: root.manualConfirm ? root.confirmRequested() : root.accept()
                }
            }
        }
    }
}
