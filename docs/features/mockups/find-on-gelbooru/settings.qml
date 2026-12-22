import QtQuick
import QtQuick.Layouts
import Panbooru
import "../tag-blacklist"

// Settings > Image lookup: with a key saved.
SettingsShell {
    sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Blacklist", "Workspaces", "Backup", "Keyboard shortcuts", "Developer", "Boorus", "Image lookup"]
    active: "Image lookup"
    SettingSection {
        title: "Image lookup"
        Text {
            Layout.fillWidth: true; Layout.bottomMargin: 8
            text: "Drop or paste an image to find its Gelbooru post. If Gelbooru doesn't have the exact file, a small copy goes to SauceNAO, a separate service. Without a key, no image is sent."
            color: Theme.textMuted; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap; lineHeight: 1.35
        }
        SettingRow {
            label: "SauceNAO key"
            hint: "Key saved. 61 searches left today"
            Row {
                spacing: 8
                PbTextField { width: 220; placeholderText: "Enter to replace" }
                PbButton { text: "Save"; enabled: false }
                PbButton { text: "Remove"; variant: "quiet" }
            }
        }
        PbButton { Layout.topMargin: 6; text: "Get a key from SauceNAO"; iconName: "external" }
    }
}
