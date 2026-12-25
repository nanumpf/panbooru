import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Viewer controls: back button, top-right icon bar and the previous/next edge buttons with their
// hover zones. Fade rules are driven by `controlsShown` (pointer activity) from the viewer.
Item {
    id: root

    property bool controlsShown: true
    property bool panelOpen: false
    property bool canPrev: false
    property bool canNext: false
    property bool favorite: false
    property bool albumOpen: false
    /// The view has a quick add album (the album button toggles the post in it) and whether the
    /// post is in it (the button turns green).
    property string quickTargetName: ""
    property bool inQuickTarget: false
    property bool fullscreen: false
    /// The post has Gelbooru notes; `notesShown` when they are drawn.
    property bool hasNotes: false
    property bool notesShown: false
    /// Developer mode is on and the post's MD5 is known.
    property bool canCopyMd5: false
    property real reservedRight: 0
    /// Back button and icon bar slide in with the open morph and out on close (web `chrome-in`).
    property bool chromeIn: true
    /// The open/close morph is flying: edge buttons stay hidden.
    property bool morphing: false
    /// Off until the viewer has decided how it opens (no animation from defaults).
    property bool motion: true
    /// Item the album picker anchors to.
    readonly property alias albumButton: albumBtn

    signal backClicked()
    signal prevClicked()
    signal nextClicked()
    signal albumClicked()
    signal favoriteClicked()
    signal downloadClicked()
    signal externalClicked()
    signal copyLinkClicked()
    signal copyMd5Clicked()
    signal fullscreenClicked()
    signal panelClicked()
    signal notesClicked()
    /// Phone layout: the ⋮ button, which holds what the narrow bar has no room for.
    signal moreClicked(var anchor)

    // Over-the-edge hover zones (previous / next).
    Item {
        id: prevZone
        x: 0; width: 75; y: parent.height * 0.18; height: parent.height * 0.64
        HoverHandler { id: prevHover; enabled: !Shell.compact }
    }
    Item {
        id: nextZone
        x: parent.width - root.reservedRight - 75; width: 75
        y: parent.height * 0.18; height: parent.height * 0.64
        HoverHandler { id: nextHover; enabled: !Shell.compact }
    }

    component EdgeButton: Rectangle {
        id: eb
        property string iconName
        property bool wanted: false
        property string label
        signal clicked()
        width: 44; height: 44; radius: 22
        color: Theme.viewerGlass
        border.width: 1
        border.color: Theme.glassBorder
        opacity: wanted && eb.enabled && !root.morphing ? 1 : 0
        visible: opacity > 0.01
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Accessible.role: Accessible.Button
        Accessible.onPressAction: eb.clicked()
        Accessible.name: label
        Icon { anchors.centerIn: parent; name: eb.iconName; color: "white"; size: 20 }
        MouseArea {
            id: ma
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: eb.clicked()
        }
        readonly property bool hovered: ma.containsMouse
    }

    EdgeButton {
        id: prevBtn
        x: 22; y: root.height / 2 - 22
        iconName: "left"; label: qsTr("Previous post")
        enabled: root.canPrev && !Shell.compact
        wanted: prevHover.hovered || hovered
        onClicked: root.prevClicked()
    }
    EdgeButton {
        id: nextBtn
        x: root.width - root.reservedRight - 22 - 44; y: root.height / 2 - 22
        iconName: "right"; label: qsTr("Next post")
        enabled: root.canNext && !Shell.compact
        wanted: nextHover.hovered || hovered
        onClicked: root.nextClicked()
    }

    component MorphNumber: NumberAnimation {
        duration: Theme.viewerMorphMs
        easing.type: Easing.BezierSpline
        easing.bezierCurve: Theme.viewerMorphCurve
    }

    // Back button, top-left.
    Rectangle {
        id: back
        objectName: "viewerBack"
        x: Shell.compact ? 8 : 20
        y: (Shell.compact ? 8 : 20) + (root.chromeIn ? 0 : -36)
        width: Math.max(44, Theme.touchTarget); height: width; radius: width / 2
        color: Theme.viewerGlass; border.width: 1; border.color: Theme.glassBorder
        opacity: root.chromeIn && root.controlsShown ? 1 : 0
        visible: opacity > 0.01
        Behavior on opacity { enabled: root.motion; MorphNumber {} }
        Behavior on y { enabled: root.motion; MorphNumber {} }
        Accessible.role: Accessible.Button
        Accessible.onPressAction: root.backClicked()
        Accessible.name: qsTr("Back to gallery")
        Icon { anchors.centerIn: parent; name: "left"; color: "white"; size: 20 }
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.backClicked() }
    }

    // Icon bar, top-right: album picker, favorite, download, Gelbooru page, fullscreen, notes (when
    // the post has some), panel.
    Rectangle {
        id: bar
        objectName: "viewerBar"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: 8 + (root.chromeIn ? 0 : -36)
        anchors.rightMargin: 8
        width: row.width + (Shell.compact ? 4 : 10)
        height: Math.max(38, Theme.touchTarget) + (Shell.compact ? 0 : 10)
        radius: Shell.compact ? height / 2 : 14
        color: Theme.viewerGlass; border.width: 1; border.color: Theme.glassBorder
        opacity: root.chromeIn && (root.controlsShown || root.panelOpen) ? 1 : 0
        visible: opacity > 0.01
        Behavior on opacity { enabled: root.motion; MorphNumber {} }
        Behavior on anchors.topMargin { enabled: root.motion; MorphNumber {} }

        component BarButton: Rectangle {
            id: bb
            property string iconName
            property string label
            property string hint: label // the tooltip
            property bool active: false
            property color tint: "white"
            signal clicked()
            width: Math.max(38, Theme.touchTarget); height: width; radius: Shell.compact ? width / 2 : 9
            color: bma.containsMouse ? "#14ffffff" : "transparent"
            Accessible.role: Accessible.Button
            Accessible.onPressAction: bb.clicked()
            Accessible.name: label
            Icon { anchors.centerIn: parent; name: bb.iconName; color: bb.tint; size: 18 }
            MouseArea {
                id: bma
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: bb.clicked()
            }
            PbToolTip { text: bb.hint; visible: bma.containsMouse && !bma.pressed }
        }

        Row {
            id: row
            anchors.centerIn: parent
            spacing: Shell.compact ? 0 : 2
            BarButton {
                id: albumBtn
                iconName: "book-image"
                label: root.quickTargetName ? qsTr("Toggle in %1").arg(root.quickTargetName) : qsTr("Album selector")
                active: root.albumOpen
                tint: root.inQuickTarget ? Theme.green : "white"
                onClicked: root.albumClicked()
            }
            BarButton { iconName: root.favorite ? "heart-fill" : "heart"; label: qsTr("Favorite"); tint: root.favorite ? "#ff899c" : "white"; onClicked: root.favoriteClicked() }
            BarButton { iconName: "download"; label: qsTr("Download original"); onClicked: root.downloadClicked() }
            BarButton { iconName: "external"; label: qsTr("Open Gelbooru page"); visible: !Shell.compact; onClicked: root.externalClicked() }
            BarButton { iconName: "link"; label: qsTr("Copy Gelbooru link"); visible: !Shell.compact; onClicked: root.copyLinkClicked() }
            BarButton { iconName: "hash"; label: qsTr("Copy MD5"); visible: root.canCopyMd5 && !Shell.compact; onClicked: root.copyMd5Clicked() }
            BarButton {
                iconName: "full"
                label: qsTr("Fullscreen")
                hint: Shortcuts.label("slideshow") ? qsTr("Fullscreen (%1: slideshow)").arg(Shortcuts.label("slideshow")) : label
                visible: !Shell.compact
                active: root.fullscreen
                onClicked: root.fullscreenClicked()
            }
            BarButton { iconName: "notes"; label: qsTr("Notes"); visible: root.hasNotes && !Shell.compact; active: root.notesShown; tint: root.notesShown ? "white" : "#99ffffff"; onClicked: root.notesClicked() }
            BarButton { objectName: "viewerDetails"; iconName: "panel"; label: qsTr("Details and tags"); active: root.panelOpen; onClicked: root.panelClicked() }
            BarButton {
                id: moreBtn
                objectName: "viewerMore"
                visible: Shell.compact
                iconName: "ellipsis-vertical"
                label: qsTr("More")
                onClicked: root.moreClicked(moreBtn)
            }
        }
    }

    /// The back button and icon bar while they are on screen, in this item's coordinates (note
    /// bubbles keep clear of them).
    readonly property var controlRects: {
        const out = [];
        for (const item of [back, bar])
            if (item.visible)
                out.push({ x: item.x, y: item.y, width: item.width, height: item.height });
        return out;
    }
    readonly property bool pointerOverControls: back.visible && backHover.hovered
        || bar.visible && barHover.hovered
    HoverHandler { id: backHover; parent: back }
    HoverHandler { id: barHover; parent: bar }
}
