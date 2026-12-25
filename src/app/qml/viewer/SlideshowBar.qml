import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// The slideshow's controls: previous, play/pause, next, the interval (opens its list), the place
// in the list, stop, and the post's time as a hairline along the bottom.
ViewerGlass {
    id: root

    required property var show          // ViewerSlideshow
    property bool shown: false
    readonly property bool hovered: hover.hovered && !Shell.compact
    readonly property bool listOpen: list.visible
    signal listClosed()

    objectName: "slideshowBar"
    radius: Shell.compact ? height / 2 : 16
    width: row.width + (Shell.compact ? 8 : 20)
    height: 52
    opacity: shown ? 1 : 0
    visible: opacity > 0.01
    Behavior on opacity { NumberAnimation { duration: Theme.fadeMs } }

    function lengthText(seconds) {
        return seconds >= 60 && seconds % 60 === 0 ? qsTr("%1 min").arg(seconds / 60) : qsTr("%1 s").arg(seconds);
    }

    // Clicks beside the buttons stay on the bar.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: wheel => wheel.accepted = true }
    HoverHandler { id: hover }

    component BarButton: IconButton {
        anchors.verticalCenter: parent.verticalCenter
        iconColor: "white"
        focusPolicy: Qt.TabFocus
    }
    Row {
        id: row
        anchors.horizontalCenter: parent.horizontalCenter
        height: parent.height
        spacing: Shell.compact ? 0 : 6

        BarButton {
            objectName: "slideshowPrevious"
            iconName: "left"
            label: qsTr("Previous post")
            enabled: root.show.canPrevious
            onClicked: root.show.step(-1)
        }
        BarButton {
            objectName: "slideshowPlay"
            readonly property bool stands: root.show.controller.standing || root.show.controller.ended
            iconName: stands ? "play" : "pause"
            label: stands ? qsTr("Play") : qsTr("Pause")
            shortcut: "Space"
            onClicked: { root.show.toggle(); root.show.viewer.revealControls(); }
        }
        BarButton {
            objectName: "slideshowNext"
            iconName: "right"
            label: qsTr("Next post")
            enabled: root.show.canNext
            onClicked: root.show.step(1)
        }
        Button {
            id: chip
            objectName: "slideshowInterval"
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: Math.max(Theme.touchTarget, chipText.implicitWidth + 20)
            implicitHeight: Math.max(28, Theme.touchTarget)
            padding: 0
            topInset: Shell.compact ? 9 : 0
            bottomInset: topInset
            focusPolicy: Qt.TabFocus
            hoverEnabled: true
            Accessible.name: qsTr("Interval")
            Accessible.description: chipText.text
            background: Rectangle {
                radius: 8
                color: chip.hovered || list.visible ? "#40ffffff" : "#26ffffff"
                FocusRing { baseRadius: 8; shown: chip.visualFocus }
            }
            contentItem: Text {
                id: chipText
                textFormat: Text.PlainText
                text: root.lengthText(Prefs.slideshowInterval)
                color: "white"
                font.pixelSize: 12
                font.family: Theme.fontFamily
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            onClicked: list.toggle(chip)
        }
        Text {
            objectName: "slideshowPosition"
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            // As wide as the last post's, so that the bar does not shift with every post.
            width: Math.ceil(widest.advanceWidth) + 12
            horizontalAlignment: Text.AlignHCenter
            text: root.show.position
            color: Theme.textDim
            font: widest.font
        }
        TextMetrics {
            id: widest
            font.pixelSize: 12
            font.family: Theme.fontFamily
            text: {
                const n = String(root.show.viewer.posts.length).replace(/./g, "8");
                return root.show.endless ? n + "8" : qsTr("%1 / %2").arg(n).arg(n);
            }
        }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: 20
            color: "#26ffffff"
        }
        BarButton {
            objectName: "slideshowStop"
            iconName: "x"
            label: qsTr("Stop slideshow")
            shortcut: Shortcuts.label("slideshow")
            onClicked: root.show.stop()
        }
    }

    Rectangle {
        id: track
        x: Shell.compact ? 26 : 15
        y: parent.height - 6
        width: parent.width - 2 * x
        height: 2
        radius: 1
        color: "#1affffff"
        Rectangle {
            width: Math.round(track.width * root.show.controller.progress)
            height: 2
            radius: 1
            color: "#d9ffffff"
        }
    }

    Popover {
        id: list
        gap: 10
        onClosed: root.listClosed()

        Column {
            objectName: "slideshowIntervals"
            width: 224

            Text {
                textFormat: Text.PlainText
                leftPadding: 10
                height: 28
                verticalAlignment: Text.AlignVCenter
                text: qsTr("Interval")
                color: Theme.textMuted
                font.pixelSize: 11
                font.family: Theme.fontFamily
            }
            Repeater {
                model: [3, 5, 10, 20, 60]
                delegate: ItemDelegate {
                    id: entry
                    required property int modelData
                    readonly property bool chosen: Prefs.slideshowInterval === modelData
                    objectName: "interval" + modelData
                    width: parent.width
                    height: Math.max(30, Theme.touchTarget)
                    padding: 0
                    text: root.lengthText(modelData)
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: chosen
                    background: Rectangle {
                        radius: Theme.radiusMenuItem
                        color: entry.chosen ? Theme.popupActive : entry.hovered || entry.visualFocus ? Theme.popupHover : "transparent"
                    }
                    contentItem: Item {
                        Text {
                            textFormat: Text.PlainText
                            x: 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: entry.text
                            color: Theme.text
                            font.pixelSize: Theme.fontSize
                            font.family: Theme.fontFamily
                        }
                        Icon {
                            visible: entry.chosen
                            anchors.right: parent.right
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            name: "check"
                            size: 16
                            color: Theme.text
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    onClicked: { Prefs.slideshowInterval = modelData; list.closeExplicit(); }
                }
            }
            Item {
                width: parent.width
                height: 11
                Rectangle { y: 5; width: parent.width; height: 1; color: Theme.separator }
            }
            Item {
                width: parent.width
                height: 48
                Column {
                    x: 10
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("Play videos to end")
                        color: Theme.text
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: qsTr("At most %1").arg(root.lengthText(Prefs.slideshowLongestVideo))
                        color: Theme.textMuted
                        font.pixelSize: 11
                        font.family: Theme.fontFamily
                    }
                }
                PbSwitch {
                    objectName: "slideshowVideosToEnd"
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("Play videos to end")
                    checked: Prefs.slideshowVideosToEnd
                    onToggled: Prefs.slideshowVideosToEnd = checked
                }
            }
        }
    }
}
