import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// One tile of the Albums / Saved searches grids: fan cover, title below, subtitle (item count or
// type) below that. Click opens (or toggles selection with a modifier or in selection mode),
// right-click asks for the context menu, rename happens inline beneath the cover.
Item {
    id: root

    property var slots: [null, null, null, null]
    property string title
    property string subtitle
    property bool pinned: false
    // Album marked "Show in safe mode": a small shield beside the title, never in a safe workspace.
    property bool shownInSafeMode: false
    readonly property bool safeBadge: shownInSafeMode && !Workspace.safeMode
    property bool selected: false
    property bool renaming: false
    property string placeholderIcon: "book-image"

    readonly property bool hovered: hover.hovered || actionsHover.hovered

    signal activated(int modifiers)
    signal menuRequested(real x, real y)
    signal coverRequested()
    signal deleteRequested()
    signal renameSubmitted(string text)
    signal renameCancelled()

    /// The page binds `renaming` and ends it on renameSubmitted / renameCancelled.
    function beginRename() {
        nameField.text = title;
        nameField.forceActiveFocus();
        nameField.selectAll();
    }

    Accessible.role: Accessible.Button
    Accessible.onPressAction: root.activated(0)
    Accessible.name: title + ", " + subtitle + (safeBadge ? ", " + qsTr("shown in safe mode") : "")
    activeFocusOnTab: true
    // Not the Enter that ends a rename: the name field passes it on.
    Keys.onReturnPressed: if (root.activeFocus) root.activated(0)
    Keys.onEnterPressed: if (root.activeFocus) root.activated(0)
    Keys.onSpacePressed: root.activated(0)

    Rectangle {
        anchors.fill: parent
        radius: 13
        color: root.selected ? "#129ab5dc" : "transparent"
        border.width: root.selected ? 1 : 0
        border.color: "#9ab5dc"
    }
    FocusRing { shown: root.activeFocus; anchors.margins: -2 }

    HoverHandler { id: hover }
    TapHandler {
        acceptedButtons: Qt.LeftButton
        gesturePolicy: TapHandler.ReleaseWithinBounds
        onTapped: (point, button) => { root.forceActiveFocus(); root.activated(Number(point.modifiers)); }
        // The right-click of a finger; no tap follows it.
        onLongPressed: if (point.device && point.device.type === PointerDevice.TouchScreen)
            root.menuRequested(point.position.x, point.position.y)
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        acceptedDevices: PointerDevice.AllDevices & ~PointerDevice.TouchScreen // a touch has no button
        onTapped: (point) => root.menuRequested(point.position.x, point.position.y)
    }

    AlbumFan {
        id: fan
        anchors.horizontalCenter: parent.horizontalCenter
        y: 18
        slots: root.slots
        hovered: root.hovered || root.activeFocus
        placeholderIcon: root.placeholderIcon
    }

    Column {
        id: labels
        anchors.top: fan.bottom
        anchors.topMargin: 12
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 8
        spacing: 4

        Row {
            visible: !root.renaming
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 6
            width: Math.min(implicitWidth, parent.width)
            Icon {
                visible: root.pinned
                name: "pin"
                size: 13
                color: Theme.textMuted
                anchors.verticalCenter: parent.verticalCenter
            }
            Icon {
                visible: root.safeBadge
                name: "shield"
                size: 13
                color: Theme.textMuted
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                textFormat: Text.PlainText
                text: root.title
                width: Math.min(implicitWidth, labels.width - (root.pinned ? 20 : 0)
                                - (root.safeBadge ? 19 : 0))
                color: Theme.text
                font.pixelSize: 14
                font.weight: Font.Medium
                font.family: Theme.fontFamily
                elide: Text.ElideRight
            }
        }
        PbTextField {
            id: nameField
            visible: root.renaming
            width: parent.width
            implicitHeight: Math.max(30, Theme.touchTarget)
            horizontalAlignment: TextInput.AlignHCenter
            maximumLength: 80
            onAccepted: {
                const t = text.trim();
                if (t.length === 0)
                    return;
                root.renameSubmitted(t);
            }
            Keys.onEscapePressed: event => { event.accepted = true; root.renameCancelled(); }
            onActiveFocusChanged: if (!activeFocus && root.renaming) root.renameCancelled();
        }
        Text {
            textFormat: Text.PlainText
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: root.subtitle
            color: Theme.textFaint
            font.pixelSize: 11
            font.family: Theme.fontFamily
            elide: Text.ElideRight
        }
    }

    // Selection badge
    Rectangle {
        visible: root.selected
        x: 9; y: 9
        width: 20; height: 20; radius: 10
        color: "#bfd3f5"
        Icon { anchors.centerIn: parent; name: "check"; size: 12; color: "#172238" }
    }

    // Hover actions (in the menu on phones)
    Row {
        id: actions
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 8
        spacing: 4
        opacity: (root.hovered || root.activeFocus) && !root.renaming ? 1 : 0
        visible: opacity > 0 && !Shell.compact
        Behavior on opacity { NumberAnimation { duration: Theme.hoverMs } }
        HoverHandler { id: actionsHover }
        IconButton {
            iconName: "image"
            label: qsTr("Edit cover")
            iconSize: 15
            implicitWidth: 28; implicitHeight: 28
            background: Rectangle { radius: 8; color: parent.hovered ? "#cc2c3442" : "#cc10131c" }
            onClicked: root.coverRequested()
        }
        IconButton {
            iconName: "trash"
            label: qsTr("Delete")
            iconSize: 15
            tone: "danger"
            implicitWidth: 28; implicitHeight: 28
            background: Rectangle { radius: 8; color: parent.hovered ? "#cc4a2d33" : "#cc10131c" }
            onClicked: root.deleteRequested()
        }
    }
}
