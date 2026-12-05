import QtQuick
import QtQuick.Layouts
import Panbooru

// The blacklist editor dialog over Settings > Blacklist. `lines` and `caretLine` go to RuleEditor;
// `note` (with an Undo button) appears under the field after a paste was split.
Item {
    id: root
    width: 1440; height: 900
    property string title: "Global blacklist"
    property string subtitle: "Applies to all workspaces. One tag or rating per line; # starts a comment."
    property var lines: []
    property int caretLine: -1
    property string note: ""
    readonly property alias dialog: dialog
    readonly property alias editor: ed

    SettingsShell {
        sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Library", "Blacklist", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
        active: "Blacklist"
        SettingSection { title: "Blacklist" }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim }

    PopupSurface {
        id: dialog
        anchors.centerIn: parent
        width: 560; height: dcol.implicitHeight + 52
        radius: Theme.radiusDialog; color: Theme.dialogBg; border.color: Theme.dialogBorder; shadowStrength: 0.6
        ColumnLayout {
            id: dcol
            x: 26; y: 26; width: parent.width - 52
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Text { Layout.fillWidth: true; text: root.title; color: "#e4e8f0"; font.pixelSize: 19; font.weight: Font.Medium }
                Text { text: "Saved"; color: Theme.green; font.pixelSize: 12 }
            }
            Text { Layout.fillWidth: true; Layout.bottomMargin: 10; wrapMode: Text.Wrap
                   text: root.subtitle; color: Theme.textMuted; font.pixelSize: Theme.fontSize }
            RuleEditor { id: ed; focused: true; lines: root.lines; caretLine: root.caretLine }
            RowLayout {
                visible: root.note !== ""
                Layout.fillWidth: true; Layout.topMargin: 4
                spacing: 10
                Text { Layout.fillWidth: true; text: root.note; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily }
                PbButton { text: "Undo"; variant: "quiet" }
            }
            RowLayout {
                Layout.fillWidth: true; Layout.topMargin: 16
                Item { Layout.fillWidth: true }
                PbButton { text: "Done"; variant: "primary" }
            }
        }
    }
}
