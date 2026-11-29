import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// The gallery's vertical scrollbar. While `marked` (an album is armed) it stays visible and
// carries review marks: the reviewed part of the track is tinted up to a gold frontier tick,
// green ticks show loaded posts already in the album, and a neutral tick the last viewed post.
// When the total is known and not everything has loaded, the bottom of the track is a hatched
// "not loaded yet" strip so the bar's length stays honest about how much is left.
//
// Not attached to the flickable (an attached bar always spans its full height): size and
// position follow `flick`, and dragging or clicking the track scrolls it.
Item {
    id: root

    property Flickable flick: null
    property var rows: null                 // JustifiedRowsModel
    property bool marked: false
    property int frontierIndex: -1
    property int lastViewedIndex: -1
    property var memberIndices: []
    property int loaded: 0
    property int total: 0                   // 0 when unknown

    readonly property int unloaded: total > loaded ? total - loaded : 0
    /// Share of the track for loaded content; the rest is the not-loaded strip (at most 25%).
    readonly property real share: marked && unloaded > 0 ? Math.max(0.75, loaded / total) : 1
    readonly property real stripGap: share < 1 ? 6 : 0
    readonly property real trackHeight: Math.max(0, height * share - stripGap)
    readonly property real headerHeight: flick && flick.headerItem ? flick.headerItem.height : 0
    readonly property real contentHeight: flick ? flick.contentHeight : 0
    property int layoutRevision: 0
    readonly property bool shown: marked || bar.active || bar.hovered || bar.pressed

    width: 12

    Connections {
        target: root.rows
        function onTotalHeightChanged() { root.layoutRevision += 1; }
        function onCountChanged() { root.layoutRevision += 1; }
    }

    function trackY(contentY) {
        if (contentHeight <= 0)
            return -1;
        return Math.max(0, Math.min(trackHeight, (headerHeight + contentY) / contentHeight * trackHeight));
    }

    // [top, bottom] track px of each index's row, merged into whole pixels for cheap drawing.
    function ticks(indices) {
        if (!rows || !indices || indices.length === 0)
            return [];
        const spans = rows.rowSpans(indices);
        const seen = {};
        const out = [];
        for (let i = 0; i + 1 < spans.length; i += 2) {
            if (spans[i] < 0)
                continue;
            const y = Math.round(trackY((spans[i] + spans[i + 1]) / 2));
            if (y < 0 || seen[y])
                continue;
            seen[y] = true;
            out.push(y);
        }
        return out;
    }

    readonly property real frontierY: {
        layoutRevision; contentHeight; trackHeight;
        if (!marked || frontierIndex < 0 || !rows)
            return -1;
        const span = rows.rowSpans([frontierIndex]);
        return span[1] < 0 ? -1 : trackY(span[1]);
    }
    readonly property var memberTicks: (layoutRevision, contentHeight, trackHeight,
                                        marked ? ticks(memberIndices) : [])
    readonly property var lastViewedTick: (layoutRevision, contentHeight, trackHeight,
                                           lastViewedIndex >= 0 ? ticks([lastViewedIndex]) : [])

    // ---- marks (under the handle) ----

    Item {
        id: marks
        width: root.width
        height: root.trackHeight
        opacity: root.shown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 200 } }

        // Reviewed part of the track.
        Rectangle {
            visible: root.frontierY > 0
            x: (root.width - width) / 2
            width: 4; radius: 2
            height: root.frontierY
            color: Qt.rgba(0.886, 0.722, 0.29, 0.28)
        }
        Rectangle {
            visible: root.frontierY >= 0
            x: 1; width: root.width - 2; height: 2; radius: 1
            y: root.frontierY - 1
            color: "#e2b84a"
        }
        Repeater {
            model: root.memberTicks
            delegate: Rectangle {
                required property var modelData
                x: 2; width: root.width - 4; height: 2; radius: 1
                y: modelData - 1
                color: Theme.green
            }
        }
        Repeater {
            model: root.lastViewedTick
            delegate: Rectangle {
                required property var modelData
                x: 2; width: root.width - 4; height: 2; radius: 1
                y: modelData - 1
                color: "#eef1f6"
            }
        }
    }

    // ---- not loaded yet ----

    Item {
        id: strip
        visible: root.share < 1
        x: (root.width - width) / 2
        y: root.trackHeight + root.stripGap
        width: 6
        height: root.height - y - 4
        clip: true
        Rectangle { anchors.fill: parent; radius: 3; color: "#1faab9d4" }
        Repeater {
            model: Math.ceil(strip.height / 6)
            delegate: Rectangle {
                required property int index
                width: 2; height: 10
                x: 2; y: index * 6 - 2
                rotation: 45
                color: "#33aab9d4"
            }
        }
        HoverHandler { id: stripHover }
        PbToolTip {
            visible: stripHover.hovered
            text: qsTr("%1 not loaded yet").arg(root.unloaded.toLocaleString(Qt.locale(), "f", 0))
        }
    }

    // ---- the bar ----

    ScrollBar {
        id: bar
        orientation: Qt.Vertical
        width: root.width
        height: root.trackHeight
        policy: ScrollBar.AsNeeded
        minimumSize: 0.06
        size: root.flick ? root.flick.visibleArea.heightRatio : 1
        active: hovered || pressed || (root.flick !== null && root.flick.moving)
        contentItem: Rectangle {
            implicitWidth: 6
            radius: 3
            color: bar.pressed ? "#99aab9d4" : "#55aab9d4"
            opacity: root.shown ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 200 } }
        }
        background: Item {}
        onPositionChanged: {
            if (pressed && root.flick)
                root.flick.contentY = root.flick.originY + position * root.flick.contentHeight;
        }
    }

    Binding {
        target: bar
        property: "position"
        value: root.flick ? root.flick.visibleArea.yPosition : 0
        when: !bar.pressed
        restoreMode: Binding.RestoreNone
    }
}
