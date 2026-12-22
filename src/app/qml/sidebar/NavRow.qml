import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// One sidebar row: icon, one-line label, optional hover close button, optional
// drop-target look. `kind`: "" | "temporary" (dashed border) | "pinned" (solid border).
FocusScope {
    id: root

    property string label
    property string iconName
    property color iconColor: active ? "#f1f1f7" : "#a5a9b4"
    property bool active: false
    property bool dropTarget: false
    property bool closable: false
    property string kind: ""
    property real progress: -1            // 0..100, -1 hides the bar
    property string closeLabel: qsTr("Close view")
    property string toolTipText: label
    readonly property bool hovered: hover.hovered
    // Rows that can be reordered by dragging: with the mouse past a small threshold, by touch
    // after a press-and-hold. `dragMoved` reports the pointer in `root` coordinates. In the phone
    // layout a hold that never moves asks for the context menu when it is let go.
    property bool draggable: false
    readonly property bool dragging: rowArea.dragging
    readonly property real pressY: rowArea.pressY   // where in the row the drag was picked up

    signal activated()
    signal closeRequested()
    signal middleClicked()
    signal contextRequested(real x, real y)
    signal dragMoved(real x, real y)
    signal dragEnded()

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

    Rectangle {
        id: bg
        anchors.fill: parent
        anchors.topMargin: 1
        anchors.bottomMargin: 1
        radius: 8
        color: root.dropTarget ? "#34465a" : root.dragging ? "#2c3240" : root.active ? "#252a35" : hover.hovered ? "#1b1e25" : "transparent"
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

    // Icon centred in the grid's icon column; label on the text line (Theme.nav*).
    readonly property Item iconItem: icon
    readonly property Item labelItem: labelText

    Icon {
        id: icon
        visible: root.iconName !== ""
        x: Theme.navIconX + (Theme.navIconSlot - size) / 2
        anchors.verticalCenter: parent.verticalCenter
        name: root.iconName
        size: 15
        color: root.iconColor
    }
    Text {
        id: labelText
        textFormat: Text.PlainText
        x: Theme.navTextX
        width: Math.max(0, closeBtn.x - x)
        anchors.verticalCenter: parent.verticalCenter
        text: root.label
        color: root.iconColor
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
        elide: Text.ElideRight
        maximumLineCount: 1
    }

    Item {
        id: closeBtn
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: root.closable ? Math.max(30, Theme.touchTarget) : 8
        height: parent.height
        visible: root.closable && (Shell.compact || hover.hovered || root.activeFocus || closeArea.containsMouse)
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
        id: rowArea
        anchors.fill: parent
        anchors.rightMargin: closeBtn.visible ? closeBtn.width : 0
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        cursorShape: dragging ? Qt.ClosedHandCursor : Qt.PointingHandCursor
        // Touch keeps flicking the list until a press-and-hold picks the row up.
        preventStealing: held || root.draggable && (!Shell.compact || dragging)
        property bool dragging: false
        property bool dragged: false        // the press became a drag: no click on release
        property bool held: false           // held in the phone layout and not moved since
        property real pressY: 0
        onPressed: mouse => {
            root.focusReason = Qt.MouseFocusReason;
            pressY = mouse.y;
            dragged = held = false;
        }
        onPressAndHold: mouse => {
            if (!Shell.compact || mouse.button !== Qt.LeftButton)
                return;
            held = true;
            if (root.draggable)
                dragging = dragged = true;
        }
        onPositionChanged: mouse => {
            if (Math.abs(mouse.y - pressY) >= Qt.styleHints.startDragDistance)
                held = false;
            if (!root.draggable || !(mouse.buttons & Qt.LeftButton))
                return;
            if (!dragging && !Shell.compact && Math.abs(mouse.y - pressY) >= Qt.styleHints.startDragDistance)
                dragging = dragged = true;
            if (dragging && !held)
                root.dragMoved(mouse.x, mouse.y);
        }
        onReleased: mouse => {
            endDrag();
            if (held) {
                held = false;
                root.contextRequested(mouse.x, mouse.y);
            }
        }
        onCanceled: {
            endDrag();
            held = false;
        }
        function endDrag() {
            if (dragging) {
                dragging = false;
                root.dragEnded();
            }
        }
        onClicked: mouse => {
            if (dragged) return;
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
