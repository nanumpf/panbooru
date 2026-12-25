import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Bottom playback bar: play/pause, seek timeline, elapsed/total time, mute and volume.
ViewerGlass {
    id: root

    required property var surface      // VideoSurface
    property bool shown: true
    readonly property bool scrubbing: seek.pressed

    // Phone layout: a pill around the round buttons, 6 px from its ends as from its top.
    radius: Shell.compact ? height / 2 : 16
    height: 52
    opacity: shown ? 1 : 0
    visible: opacity > 0.01
    Behavior on opacity { NumberAnimation { duration: Theme.fadeMs } }

    readonly property var player: surface.player
    function clock(ms) {
        const s = Math.max(0, Math.floor((ms || 0) / 1000));
        return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
    }

    // Swallow clicks so they do not toggle playback.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: wheel => wheel.accepted = true }

    Row {
        anchors.fill: parent
        anchors.leftMargin: Shell.compact ? 2 : 10
        anchors.rightMargin: Shell.compact ? 2 : 14
        spacing: 8

        IconButton {
            id: playButton
            anchors.verticalCenter: parent.verticalCenter
            iconName: root.surface.playing ? "pause" : "play"
            label: root.surface.playing ? qsTr("Pause") : qsTr("Play")
            shortcut: "Space"
            iconColor: "white"
            focusPolicy: Qt.TabFocus
            onClicked: root.surface.togglePlayback()
        }
        Text {
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            text: root.clock(root.player.position)
            color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily
            width: 40; horizontalAlignment: Text.AlignRight
        }
        PbSlider {
            id: seek
            anchors.verticalCenter: parent.verticalCenter
            // The rest of the row; the phone layout has no volume slider.
            width: parent.width - playButton.width - 40 - 40 - muteButton.width
                   - (volume.visible ? volume.width + 8 : 0) - 4 * 8
            focusPolicy: Qt.TabFocus
            from: 0
            to: Math.max(1, root.player.duration)
            Accessible.name: qsTr("Timeline")
            // Follow playback unless the user is scrubbing.
            Binding on value { when: !seek.pressed; value: root.player.position }
            onMoved: root.player.seek(value)
        }
        Text {
            textFormat: Text.PlainText
            anchors.verticalCenter: parent.verticalCenter
            text: root.clock(root.player.duration)
            color: Theme.textDim; font.pixelSize: 12; font.family: Theme.fontFamily
            width: 40
        }
        IconButton {
            id: muteButton
            anchors.verticalCenter: parent.verticalCenter
            enabled: !root.surface.forceMuted
            iconName: root.surface.muted || root.surface.forceMuted || root.surface.volume === 0 ? "volume-off" : "volume"
            label: root.surface.muted ? qsTr("Unmute") : qsTr("Mute")
            iconColor: "white"
            focusPolicy: Qt.TabFocus
            onClicked: root.surface.toggleMute()
        }
        PbSlider {
            id: volume
            visible: !Shell.compact // a phone has volume buttons
            anchors.verticalCenter: parent.verticalCenter
            width: 90
            focusPolicy: Qt.TabFocus
            from: 0; to: 1
            Accessible.name: qsTr("Volume")
            value: root.surface.muted ? 0 : root.surface.volume
            onMoved: root.surface.setVolume(value)
        }
    }
}
