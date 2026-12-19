import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Right sidebar: details card over the tag card in one scrolling region, resizable from its left
// edge. `reserved` is the width taken from the stage (animated by the viewer); the panel slides
// with it. Scroll resets to the top for another post, not when the open one gains a copy.
Item {
    id: root

    property var post: null
    property var tagGroups: []
    property real fileSize: -1
    property real panelWidth: 310
    property real reserved: 0
    property bool open: false
    readonly property real minWidth: 160
    readonly property real maxWidth: 560
    signal tagActivated(string tag, string mode, var anchor)
    signal openOriginalPost()
    signal openCopy(string id)
    signal widthEdited(real width)

    visible: reserved > 0.5 || open
    x: parent.width - reserved
    y: 64
    width: panelWidth - 8
    height: parent.height - 72

    readonly property string postId: post ? String(post.id) : ""
    onPostIdChanged: flick.contentY = 0

    // Wheel over the panel's strip never reaches the stage, which would swipe or step posts: the
    // list's WheelScroller leaves horizontal swipes, overscroll at the ends and the margins around
    // the list unaccepted. Spans the full height and width the panel takes from the stage.
    MouseArea {
        x: 0
        y: -root.y
        width: root.parent ? root.parent.width - root.x : root.width
        height: root.parent ? root.parent.height : root.height
        acceptedButtons: Qt.NoButton
        onWheel: wheel => wheel.accepted = true
    }

    Flickable {
        id: flick
        WheelScroller { flickable: flick }
        anchors.fill: parent
        contentWidth: width
        contentHeight: stack.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 6 }

        Column {
            id: stack
            width: flick.width - 2
            spacing: 8
            DetailsPanel {
                width: parent.width
                post: root.post
                fileSize: root.fileSize
                onOpenOriginalPost: root.openOriginalPost()
                onOpenCopy: id => root.openCopy(id)
            }
            TagPanel {
                width: parent.width
                groups: root.tagGroups
                visible: root.tagGroups.length > 0
                onTagActivated: (tag, mode, anchor) => root.tagActivated(tag, mode, anchor)
            }
        }
    }

    // Resize handle on the left edge.
    MouseArea {
        x: -10
        width: 16
        height: parent.height
        cursorShape: Qt.SizeHorCursor
        property real startX: 0
        property real startWidth: 0
        onPressed: mouse => { startX = mapToItem(null, mouse.x, 0).x; startWidth = root.panelWidth; }
        onPositionChanged: mouse => {
            if (!pressed)
                return;
            const gx = mapToItem(null, mouse.x, 0).x;
            root.widthEdited(Math.max(root.minWidth, Math.min(root.maxWidth, startWidth + startX - gx)));
        }
    }
}
