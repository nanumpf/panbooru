import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// "Review…" from Settings > Library or the finished refresh task: held changes, one row each.
// Nothing changes until the owner chooses; "Keep" remembers the choice for that upstream value.
Item {
    width: 1440; height: 900
    SettingsShell {
        sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Library", "Blacklist", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
        active: "Library"
        SettingSection { title: "Library" }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim }

    component Row2: Rectangle {
        id: r
        property real hue: 0.5
        property string title; property string detail; property color tint: Theme.text
        property string apply: "Apply"
        Layout.fillWidth: true; Layout.preferredHeight: 64
        radius: 10; color: "#08ffffff"
        RowLayout {
            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
            spacing: 12
            Tile { Layout.preferredWidth: 44; Layout.preferredHeight: 44; radius: 10; hue: r.hue; seed: 9 }
            Column {
                Layout.fillWidth: true; spacing: 3
                Text { text: r.title; color: r.tint; font.pixelSize: 13 }
                Text { width: parent.width; text: r.detail; color: Theme.textMuted; font.pixelSize: 11; elide: Text.ElideRight }
            }
            TaskButton { text: r.apply }
            TaskButton { text: "Keep"; quiet: true }
        }
    }

    PopupSurface {
        anchors.centerIn: parent
        width: 640; height: dcol.implicitHeight + 52
        radius: Theme.radiusDialog; color: Theme.dialogBg; border.color: Theme.dialogBorder; shadowStrength: 0.6
        ColumnLayout {
            id: dcol
            x: 26; y: 26; width: parent.width - 52
            spacing: 6
            Text { text: "Review changes"; color: "#e4e8f0"; font.pixelSize: 19; font.weight: Font.Medium }
            Text { Layout.fillWidth: true; Layout.bottomMargin: 10; wrapMode: Text.Wrap
                   text: "Gelbooru changed these saved posts in ways that need your call. Until you choose, they keep their saved version."
                   color: Theme.textMuted; font.pixelSize: Theme.fontSize }
            Row2 { hue: 0.08; title: "Rating: General → Sensitive"; tint: Theme.yellow; detail: "Already hidden in safe workspaces · Wallpapers" }
            Row2 { hue: 0.6; title: "Rating: Questionable → General"; tint: Theme.yellow; detail: "Would show in safe workspaces · Favorites" }
            Row2 { hue: 0.33; title: "Rating: General → Explicit"; tint: Theme.yellow; detail: "Already hidden in safe workspaces · Scenery" }
            Row2 { hue: 0.9; title: "File replaced on Gelbooru"; apply: "Download"; detail: "New file 3840 × 2160, 7.1 MB. Your original stays as an older version." }
            Row2 { hue: 0.75; title: "14 tags removed"; detail: "highres, absurdres, long hair, smile and 10 more · 2 added" }
            RowLayout {
                Layout.fillWidth: true; Layout.topMargin: 14
                spacing: 8
                PbButton { text: "Apply all"; variant: "quiet" }
                PbButton { text: "Keep all"; variant: "quiet" }
                Item { Layout.fillWidth: true }
                PbButton { text: "Done"; variant: "primary" }
            }
        }
    }
}
