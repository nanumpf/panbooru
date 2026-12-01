import QtQuick
import QtQuick.Layouts
import Panbooru

// Settings > Library (new section): storage summary, automatic metadata refresh and the
// library-wide manual refresh.
SettingsShell {
    sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Library", "Blacklist", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
    active: "Library"

    SettingSection {
        title: "Library"
        SettingRow {
            label: "Storage"
            hint: "18.6 GB on this Mac · originals 17.8 GB, thumbnails 640 MB"
            PbButton { text: "Show storage" }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.topMargin: 6; Layout.bottomMargin: 6; color: "#262b34" }
        SettingRow {
            label: "Keep saved posts up to date"
            hint: "Checks a few hundred saved posts a day on Gelbooru, oldest check first, and when you open a post that was last checked over a month ago."
            PbSwitch { checked: true }
        }
        SettingRow {
            label: "Tag changes"
            hint: "Added tags and small corrections apply on their own. Rating changes, replaced files and large removals always wait for you."
            PbComboBox { model: ["Apply small changes", "Ask for every change"]; implicitWidth: 210 }
        }
        SettingRow {
            label: "Refresh all saved posts"
            hint: "Last full refresh 3 weeks ago · 9,842 posts, about 15 minutes. Progress shows in Tasks."
            PbButton { text: "Refresh now" }
        }
        SettingRow {
            label: "Waiting for review"
            hint: "3 rating changes, 1 replaced file, 1 large tag removal"
            PbButton { text: "Review…" }
        }
    }
    SettingSection {
        title: "Blacklist"
        Text { Layout.fillWidth: true; text: "Posts with these tags are hidden in searches and blurred in your collections."; color: Theme.textMuted; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap }
    }
}
