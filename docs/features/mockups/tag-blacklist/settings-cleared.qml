import QtQuick
import QtQuick.Layouts
import Panbooru

// Settings > Blacklist right after Clear: the workspace list is empty (button shows no count,
// Clear disabled) and a toast offers Undo.
SettingsShell {
    id: shell
    sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Library", "Blacklist", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
    active: "Blacklist"

    SettingSection {
        title: "Blacklist"
        Text {
            Layout.fillWidth: true; Layout.bottomMargin: 8
            text: "Gelbooru searches leave out posts with these tags. Your albums and favorites blur them."
            color: Theme.textMuted; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap; lineHeight: 1.35
        }
        SettingRow {
            label: "Use global blacklist"
            hint: "In Main. Turn off to use only Main's own list."
            PbSwitch { checked: true }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.topMargin: 6
            CountButton { text: "Edit global blacklist…"; count: "12 tags"; Layout.preferredWidth: 320 }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.topMargin: 4; Layout.bottomMargin: 10
            spacing: 8
            CountButton { text: "Edit blacklist for Main…"; count: ""; Layout.preferredWidth: 320 }
            PbButton { text: "Clear"; variant: "quiet"; enabled: false }
        }
        SettingRow {
            label: "In albums and favorites"
            hint: "Your own saved posts are blurred by default; click one to see it."
            PbComboBox { model: ["Blur", "Hide", "Show"]; implicitWidth: 170 }
        }
    }

    ToastPill {
        parent: shell
        tid: "t"; message: "Cleared blacklist for Main"; tone: "success"; actionLabel: "Undo"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: 28
    }
}
