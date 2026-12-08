import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// One sidebar row: icon or cover, one-line label, optional hover close button, optional
// drop-target look. `kind`: "" | "temporary" (dashed border) | "pinned" (solid border).
FocusScope {
    id: root

    property string label
    property string iconName
    property string coverSource
    property bool coverBlurred: false     // a blacklisted post as the cover (tag blacklist)
    property color iconColor: active ? "#f1f1f7" : "#a5a9b4"
    property bool active: false
    property bool dropTarget: false
    property bool closable: false
    property string kind: ""
    property real progress: -1            // 0..100, -1 hides the bar
    property string closeLabel: qsTr("Close view")
    property string toolTipText: label
    readonly property bool hovered: hover.hovered

    signal activated()
    signal closeRequested()
    signal middleClicked()
    signal contextRequested(real x, real y)

    height: 33
    width: parent ? parent.width : 200
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.onPressAction: root.activated()
    Accessible.name: label
    Accessible.focusable: true
    Keys.onReturnPressed: root.activated()
    Keys.onEnterPressed: root.activated()
    Keys.onSpacePressed: root.activated()

    Rectangle {
        id: bg
        anchors.fill: parent
        anchors.topMargin: 1
        anchors.bottomMargin: 1
        radius: 8
        color: root.dropTarget ? "#34465a" : root.active ? "#252a35" : hover.hovered ? "#1b1e25" : "transparent"
        border.width: root.dropTarget || root.kind !== "" ? 1 : 0
        border.color: root.dropTarget ? "#90a9c5" : "#303641"

        // Dashed border for open-but-unpinned albums.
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
                const r = 8, w = width - 1, h = height - 1;
                ctx.beginPath();
                ctx.moveTo(r + 0.5, 0.5);
                ctx.arcTo(w, 0.5, w, h, r);
                ctx.arcTo(w, h, 0.5, h, r);
                ctx.arcTo(0.5, h, 0.5, 0.5, r);
                ctx.arcTo(0.5, 0.5, w, 0.5, r);
                ctx.stroke();
            }
        }

        Rectangle {
            visible: root.progress >= 0
            x: 10
            y: parent.height - 4
            height: 2
            radius: 1
            width: (parent.width - 20) * Math.min(100, root.progress) / 100
            color: Theme.blue
            opacity: 0.6
        }

        FocusRing { shown: root.visualFocus; baseRadius: 8 }
    }

    readonly property bool visualFocus: activeFocus && focusReason !== Qt.MouseFocusReason
    property int focusReason: Qt.OtherFocusReason
    onActiveFocusChanged: if (!activeFocus) focusReason = Qt.OtherFocusReason

    Row {
        id: content
        anchors.left: parent.left
        anchors.right: closeBtn.left
        anchors.leftMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        spacing: 10

        Item {
            width: 25
            height: 25
            anchors.verticalCenter: parent.verticalCenter
            visible: root.coverSource !== "" || root.iconName !== ""
            // Reserve the cover slot only when a cover is shown; icons are 15px.
            SquircleImage {
                id: cover
                visible: root.coverSource !== "" && !root.coverBlurred
                anchors.fill: parent
                radius: 6
                source: root.coverSource
                sourceSize: Qt.size(50, 50)
            }
            Loader {
                anchors.fill: parent
                active: root.coverSource !== "" && root.coverBlurred
                sourceComponent: BlurredCover { radius: 6; source: root.coverSource }
            }
            Icon {
                visible: root.coverSource === ""
                anchors.centerIn: parent
                name: root.iconName
                size: 15
                color: root.iconColor
            }
        }
        Text {
            width: parent.width - 35
            anchors.verticalCenter: parent.verticalCenter
            text: root.label
            color: root.active ? "#f1f1f7" : root.iconColor
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
            elide: Text.ElideRight
            maximumLineCount: 1
        }
    }

    Item {
        id: closeBtn
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: root.closable ? 30 : 8
        height: parent.height
        visible: root.closable && (hover.hovered || root.activeFocus || closeArea.containsMouse)
        Icon {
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
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: root.closeRequested()
        }
    }
    MouseArea {
        anchors.fill: parent
        anchors.rightMargin: closeBtn.visible ? closeBtn.width : 0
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
        visible: !Shell.compact && hover.hovered && root.toolTipText !== "" && content.children[1].truncated
        delay: 700
    }
}
