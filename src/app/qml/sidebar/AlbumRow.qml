import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window
import Panbooru

// One album in the sidebar: a square cover in the icon column and the name on the text line
// (Theme.nav*), on NavRow's row look (docs/superpowers/specs/2026-12-09-sidebar-album-banners-design.md).
// Same signals as NavRow. `kind`: "" | "temporary" (dashed outline) | "pinned".
FocusScope {
    id: root

    property string label
    property string coverSource
    property bool coverBlurred: false     // a blacklisted post as the cover (tag blacklist)
    property bool active: false
    property bool dropTarget: false
    property bool closable: false
    property string kind: ""
    property string closeLabel: qsTr("Close album")
    property string toolTipText: label
    readonly property bool hovered: hover.hovered

    readonly property bool coverFailed: coverSource !== "" && !coverBlurred && sharp.status === Image.Error
    readonly property bool showsCover: coverSource !== "" && (coverBlurred || sharp.status === Image.Ready)
    readonly property color fillColor: dropTarget ? "#34465a" : active ? "#252a35" : hovered ? "#1b1e25" : "transparent"
    readonly property color outlineColor: dropTarget ? "#90a9c5" : "transparent"

    readonly property Item coverItem: coverSlot
    readonly property Item labelItem: labelText
    readonly property Item closeItem: closeBtn
    readonly property Item fallbackIcon: placeholder

    signal activated()
    signal closeRequested()
    signal middleClicked()
    signal contextRequested(real x, real y)

    height: 40
    width: parent ? parent.width : 200
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.onPressAction: root.activated()
    Accessible.name: label
    Accessible.focusable: true
    Keys.onReturnPressed: root.activated()
    Keys.onEnterPressed: root.activated()
    Keys.onSpacePressed: root.activated()

    readonly property bool visualFocus: activeFocus && focusReason !== Qt.MouseFocusReason
    property int focusReason: Qt.OtherFocusReason
    onActiveFocusChanged: if (!activeFocus) focusReason = Qt.OtherFocusReason

    readonly property int radius: 8
    readonly property real decodeScale: Math.max(2, Screen.devicePixelRatio)

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 1
        anchors.bottomMargin: 1
        radius: root.radius
        color: root.fillColor
        border.width: root.outlineColor.a > 0 ? 1 : 0
        border.color: root.outlineColor

        // Dashed outline for open-but-unpinned albums.
        Canvas {
            anchors.fill: parent
            visible: root.kind === "temporary" && !root.dropTarget
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d");
                ctx.reset();
                ctx.strokeStyle = "#424957";
                ctx.lineWidth = 1;
                ctx.setLineDash([3, 3]);
                const r = root.radius, w = width - 1, h = height - 1;
                ctx.beginPath();
                ctx.moveTo(r + 0.5, 0.5);
                ctx.arcTo(w, 0.5, w, h, r);
                ctx.arcTo(w, h, 0.5, h, r);
                ctx.arcTo(0.5, h, 0.5, 0.5, r);
                ctx.arcTo(0.5, 0.5, w, 0.5, r);
                ctx.stroke();
            }
        }
        FocusRing { shown: root.visualFocus; baseRadius: root.radius }
    }

    // The cover: a square in the icon column. A quiet tile while it loads or when there is none.
    Item {
        id: coverSlot
        x: Theme.navIconX
        width: Theme.navIconSlot
        height: Theme.navIconSlot
        anchors.verticalCenter: parent.verticalCenter
        Rectangle {
            anchors.fill: parent
            visible: !root.showsCover
            radius: 7
            color: "#1b1e25"
            border.width: 1
            border.color: "#282c35"
        }
        SquircleImage {
            id: sharp
            objectName: "sharpCover"
            anchors.fill: parent
            visible: !root.coverBlurred && status === Image.Ready
            radius: 7
            source: root.coverBlurred ? "" : root.coverSource
            // One decode size for every sidebar width (a size change restarts the load).
            sourceSize: Qt.size(Theme.navIconSlot * root.decodeScale, Theme.navIconSlot * root.decodeScale)
        }
        Loader {
            anchors.fill: parent
            active: root.coverSource !== "" && root.coverBlurred
            sourceComponent: BlurredCover { objectName: "blurredCover"; radius: 7; source: root.coverSource }
        }
    }

    Icon {
        id: placeholder
        parent: coverSlot
        visible: !root.showsCover
        anchors.centerIn: parent
        name: "book-image"
        size: 14
        color: "#6e7482"
    }
    Text {
        id: labelText
        x: Theme.navTextX
        width: Math.max(0, closeBtn.x - x)
        anchors.verticalCenter: parent.verticalCenter
        text: root.label
        color: root.active ? "#f1f1f7" : "#a5a9b4"
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
        elide: Text.ElideRight
        maximumLineCount: 1
    }

    Item {
        id: closeBtn
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: root.closable ? 30 : 10
        height: parent.height
        visible: root.closable // keeps its place for the label either way; hidden from screen readers
        readonly property bool shown: root.closable && (hover.hovered || root.activeFocus || closeArea.containsMouse)
        Icon {
            visible: closeBtn.shown
            anchors.centerIn: parent
            name: "x"
            size: 14
            color: closeArea.containsMouse ? "#ffffff" : "#999999"
        }
        Accessible.role: Accessible.Button
        Accessible.onPressAction: root.closeRequested()
        Accessible.name: root.closeLabel
        MouseArea {
            id: closeArea
            anchors.fill: parent
            enabled: closeBtn.shown
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.closeRequested()
        }
    }
    MouseArea {
        anchors.fill: parent
        anchors.rightMargin: closeBtn.shown ? closeBtn.width : 0
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        cursorShape: Qt.PointingHandCursor
        onPressed: root.focusReason = Qt.MouseFocusReason
        onClicked: mouse => {
            if (mouse.button === Qt.MiddleButton) root.middleClicked();
            else if (mouse.button === Qt.RightButton) root.contextRequested(mouse.x, mouse.y);
            else root.activated();
        }
    }

    HoverHandler { id: hover }

    ToolTip {
        text: root.toolTipText
        visible: !Shell.compact && hover.hovered && root.toolTipText !== "" && labelText.truncated
        delay: 700
    }
}
