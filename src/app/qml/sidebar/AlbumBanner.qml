import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window
import Panbooru

// One album in the sidebar: the cover fills the row as a banner, darkened toward the name by a
// scrim from the sidebar's color (docs/superpowers/specs/2026-12-09-sidebar-album-banners-design.md).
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

    // Scrim alphas at the left, middle and right: lighter on hover, lightest when active.
    readonly property var scrim: active ? [0.90, 0.40, 0.06] : hovered ? [0.90, 0.50, 0.15] : [0.90, 0.60, 0.25]
    readonly property bool coverFailed: coverSource !== "" && !coverBlurred && sharp.status === Image.Error
    readonly property bool showsCover: coverSource !== "" && (coverBlurred || sharp.status === Image.Ready)
    readonly property color outlineColor: dropTarget ? "#90a9c5" : active ? "#c4d0e4" : "transparent"

    readonly property Item labelItem: labelText
    readonly property Item closeItem: closeBtn
    readonly property Item fallbackIcon: placeholder

    signal activated()
    signal closeRequested()
    signal middleClicked()
    signal contextRequested(real x, real y)

    height: 42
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

    readonly property int radius: 9
    readonly property real decodeScale: Math.max(2, Screen.devicePixelRatio)

    // Base: what shows with no cover, or while it loads.
    Rectangle { anchors.fill: parent; radius: root.radius; color: "#1b1e25" }

    SquircleImage {
        id: sharp
        objectName: "sharpCover"
        anchors.fill: parent
        visible: !root.coverBlurred && status === Image.Ready
        radius: root.radius
        placeholderColor: "#1b1e25"
        source: root.coverBlurred ? "" : root.coverSource
        // One decode size for every sidebar width (a size change restarts the load), with the
        // row's height so wide covers stay sharp when cropped.
        sourceSize: Qt.size(Theme.sidebarMax * root.decodeScale, root.height * root.decodeScale)
    }
    Loader {
        anchors.fill: parent
        active: root.coverSource !== "" && root.coverBlurred
        sourceComponent: BlurredCover { objectName: "blurredCover"; radius: root.radius; source: root.coverSource }
    }

    // Legibility scrim: the sidebar's color fading out to the right.
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        visible: root.showsCover
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: Qt.rgba(0x10 / 255, 0x11 / 255, 0x15 / 255, root.scrim[0]) }
            GradientStop { position: 0.55; color: Qt.rgba(0x10 / 255, 0x11 / 255, 0x15 / 255, root.scrim[1]) }
            GradientStop { position: 1.0; color: Qt.rgba(0x10 / 255, 0x11 / 255, 0x15 / 255, root.scrim[2]) }
        }
    }
    // Without a cover, hover and active still show.
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        visible: !root.showsCover && (root.active || root.hovered)
        color: root.active ? "#252a35" : "#22252d"
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        visible: root.dropTarget
        color: "#34465a"
        opacity: 0.7
    }
    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: "transparent"
        border.width: root.outlineColor.a > 0 ? 1 : 0
        border.color: root.outlineColor
    }
    // Dashed outline for open-but-unpinned albums, light enough to show over a cover.
    Canvas {
        anchors.fill: parent
        visible: root.kind === "temporary" && !root.dropTarget
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d");
            ctx.reset();
            ctx.strokeStyle = "#8a93a3";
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

    Icon {
        id: placeholder
        visible: !root.showsCover
        x: Theme.navIconX + (Theme.navIconSlot - size) / 2
        anchors.verticalCenter: parent.verticalCenter
        name: "book-image"
        size: 15
        color: "#6e7482"
    }
    Text {
        id: labelText
        x: Theme.navTextX
        width: Math.max(0, closeBtn.x - x)
        anchors.verticalCenter: parent.verticalCenter
        text: root.label
        color: root.active ? "#ffffff" : "#d6d9e0"
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
        font.weight: root.active ? Font.DemiBold : Font.Normal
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
            color: closeArea.containsMouse ? "#ffffff" : "#c9ccd3"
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
