import QtQuick
import Panbooru

// One exploration-view row with optional lineage drawing. Wraps the real NavRow.
//   depth: 0 root, 1 child, 2 grandchild (deeper views are drawn at 2).
//   lines: draw connectors; elbow: this row hangs off its parent; last: last sibling;
//   stem: this row has children below (line leaves the icon); pass: [levels] whose
//   vertical lines continue through this row.
Item {
    id: root
    property string label
    property string icon: "search"
    property color tint: Theme.blue
    property int depth: 0
    property bool active: false
    property bool hovered: false
    property bool lines: false
    property color lineColor: "#4a5160"
    property bool elbow: depth > 0
    property bool last: false
    property bool stem: false
    property var pass: []
    property var half: []               // levels whose line ends in this row
    property real indent: 16
    property string trailing: ""        // muted text at the right (group count)
    property string chevron: ""         // "down" | "right" (group toggle)
    property bool family: false         // faint family wash (hover of a relative)
    property bool showClose: hovered

    width: 222
    height: 33

    readonly property real iconX: 22.5     // icon center inside a NavRow
    function levelX(d) { return iconX + indent * d; }

    Rectangle {
        visible: root.family && !root.active && !root.hovered
        x: root.indent * root.depth; width: root.width - x
        y: 1; height: root.height - 2; radius: 8
        color: "#13151a"
    }
    Rectangle {
        visible: root.hovered && !root.active
        x: root.indent * root.depth; width: root.width - x
        y: 1; height: root.height - 2; radius: 8
        color: "#1b1e25"
    }
    NavRow {
        x: root.indent * root.depth
        width: root.width - x
        label: root.label
        iconName: root.icon
        iconColor: root.tint
        active: root.active
    }
    Text {
        visible: root.trailing !== ""
        anchors.right: parent.right; anchors.rightMargin: root.chevron !== "" ? 30 : 12
        anchors.verticalCenter: parent.verticalCenter
        text: root.trailing
        color: Theme.textFaint
        font.pixelSize: 12; font.family: Theme.fontFamily
    }
    Icon {
        visible: root.chevron !== ""
        anchors.right: parent.right; anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        name: "right"
        rotation: root.chevron === "down" ? 90 : 0
        size: 13
        color: Theme.textFaint
    }
    Item {
        visible: root.showClose && root.chevron === ""
        anchors.right: parent.right
        width: 30; height: parent.height
        Icon { anchors.centerIn: parent; name: "x"; size: 14; color: "#999999" }
    }

    Canvas {
        id: cv
        visible: root.lines
        x: 0; y: -2
        width: root.width; height: root.height + 4
        onPaint: {
            const ctx = getContext("2d");
            ctx.reset();
            ctx.strokeStyle = root.lineColor;
            ctx.lineWidth = 1;
            const top = 0, mid = 2 + root.height / 2, bottom = height;
            const px = function (d) { return Math.round(root.levelX(d)) + 0.5; };
            for (const d of root.pass) {
                ctx.beginPath(); ctx.moveTo(px(d), top); ctx.lineTo(px(d), bottom); ctx.stroke();
            }
            for (const d of root.half) {
                ctx.beginPath(); ctx.moveTo(px(d), top); ctx.lineTo(px(d), mid + 8); ctx.stroke();
            }
            if (root.elbow) {
                const x = px(root.depth - 1);
                const ex = root.levelX(root.depth) - 10;
                const r = 4;
                ctx.beginPath();
                ctx.moveTo(x, top);
                ctx.lineTo(x, mid - r);
                ctx.quadraticCurveTo(x, mid, x + r, mid);
                ctx.lineTo(ex, mid);
                ctx.stroke();
                if (!root.last) {
                    ctx.beginPath(); ctx.moveTo(x, mid - r); ctx.lineTo(x, bottom); ctx.stroke();
                }
            }
            if (root.stem) {
                const x = px(root.depth);
                ctx.beginPath(); ctx.moveTo(x, mid + 11); ctx.lineTo(x, bottom); ctx.stroke();
            }
        }
    }
}
