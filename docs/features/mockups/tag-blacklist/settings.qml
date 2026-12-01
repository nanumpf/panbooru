import QtQuick
import QtQuick.Layouts
import Panbooru

// Settings > Blacklist: the global rules as plain text (one rule per line, colored like the search
// field, autocomplete while typing), how matches show, and per-rule hit counts.
SettingsShell {
    id: shell
    sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Library", "Blacklist", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
    active: "Blacklist"
    Tok { id: k }

    SettingSection {
        title: "Blacklist"
        Text {
            Layout.fillWidth: true; Layout.bottomMargin: 8
            text: "Posts that match a rule are hidden in searches and blurred in your albums and favorites. One rule per line: every tag on a line must match, -tag excludes."
            color: Theme.textMuted; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap; lineHeight: 1.35
        }
        RuleEditor {
            id: ed
            focused: true
            caretLine: 5
            lines: [
                k.g("spider"),
                k.g("blood") + " " + k.neg(k.g("comic")),
                k.a("artist_name"),
                k.m("photo_(medium)"),
                k.r("questionable") + " " + k.g("feet"),
                k.g("insec")
            ]
            counts: ["4 this week", "12 this week", "", "31 this week", "2 this week", ""]
        }
        Text { Layout.topMargin: 4; Layout.bottomMargin: 10; text: "Saved as you type · 5 rules"; color: Theme.textFaint; font.pixelSize: 11 }
        SettingRow {
            label: "In searches"
            hint: "Hidden posts leave no gap. A quiet note above the gallery counts them and can show them for this search."
            PbComboBox { model: ["Hide", "Blur"]; implicitWidth: 170 }
        }
        SettingRow {
            label: "In albums and favorites"
            hint: "Your own saved posts are blurred by default; click one to see it."
            PbComboBox { model: ["Blur", "Hide", "Show"]; implicitWidth: 170 }
        }
        SettingRow {
            label: "Workspaces"
            hint: "Main uses the global blacklist with 1 rule turned off and 2 of its own."
            PbButton { text: "Edit for Main" }
        }
    }

    // autocomplete under the caret line (same look as the search field's suggestions)
    PopupSurface {
        parent: shell
        x: 475; y: 340
        width: 290; height: sug.implicitHeight + 12
        radius: 12
        Column {
            id: sug
            x: 6; y: 6; width: parent.width - 12
            Repeater {
                model: [ { n: "insect", c: "120,331" }, { n: "insect_girl", c: "8,211" }, { n: "insect_wings", c: "22,108" }, { n: "insects", c: "1,402" } ]
                Rectangle {
                    required property var modelData
                    required property int index
                    width: sug.width; height: 32; radius: Theme.radiusMenuItem
                    color: index === 0 ? Theme.popupActive : "transparent"
                    Text { x: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.n; color: Theme.blue; font.pixelSize: 13 }
                    Text { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.c; color: Theme.textFaint; font.pixelSize: 11 }
                }
            }
        }
    }
}
