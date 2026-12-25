import QtQuick
import QtQuick.Controls.Basic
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

    readonly property bool coverFailed: coverSlot.coverFailed
    readonly property bool showsCover: coverSlot.showsCover
    readonly property color fillColor: dropTarget ? "#34465a" : active ? "#252a35" : hovered ? "#1b1e25" : "transparent"
    readonly property color outlineColor: dropTarget ? "#90a9c5" : "transparent"

    readonly property Item coverItem: coverSlot
    readonly property Item labelItem: labelText
    readonly property Item closeItem: closeBtn
    readonly property Item fallbackIcon: coverSlot.fallbackIcon

    signal activated()
    signal closeRequested()
    signal middleClicked()
    signal contextRequested(real x, real y)

    /// Requests a cover that failed to load once more.
    function retryCover() { coverSlot.retry(); }

    height: Math.max(33, Theme.touchTarget)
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

    // The cover: a square in the icon column.
    AlbumCover {
        id: coverSlot
        x: Theme.navIconX
        width: Theme.navIconSlot
        height: Theme.navIconSlot
        anchors.verticalCenter: parent.verticalCenter
        source: root.coverSource
        blurred: root.coverBlurred
    }
    Text {
        id: labelText
        textFormat: Text.PlainText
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
        width: root.closable ? Math.max(30, Theme.touchTarget) : 10
        height: parent.height
        visible: root.closable // keeps its place for the label either way; hidden from screen readers
        readonly property bool shown: root.closable && (Shell.compact || hover.hovered || root.activeFocus || closeArea.containsMouse)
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
        property bool byTouch: false
        onPressed: mouse => {
            root.focusReason = Qt.MouseFocusReason;
            byTouch = mouse.source !== Qt.MouseEventNotSynthesized; // only right in the press itself
        }
        // The right-click of a finger. A long mouse press still clicks.
        onPressAndHold: mouse => {
            if (byTouch && mouse.button === Qt.LeftButton)
                root.contextRequested(mouse.x, mouse.y);
            else
                mouse.accepted = false;
        }
        onClicked: mouse => {
            if (mouse.button === Qt.MiddleButton) root.middleClicked();
            else if (mouse.button === Qt.RightButton) root.contextRequested(mouse.x, mouse.y);
            else root.activated();
        }
    }

    HoverHandler { id: hover }

    ToolTip {
        id: labelTip
        text: root.toolTipText
        visible: !Shell.compact && hover.hovered && root.toolTipText !== "" && labelText.truncated
        delay: 700
        // The Basic style's own, but plain: the name comes from outside the app.
        contentItem: Text {
            text: labelTip.text
            textFormat: Text.PlainText
            font: labelTip.font
            wrapMode: Text.Wrap
            color: labelTip.palette.toolTipText
        }
    }
}
