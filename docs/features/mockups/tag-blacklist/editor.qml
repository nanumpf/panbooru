import QtQuick
import QtQuick.Layouts
import Panbooru

// The blacklist editor (here the global list): plain text, one tag or rating per line, colored
// like the search field, with the search field's autocomplete. A line with several terms or a
// leading "-" is underlined red and ignored; an unknown tag gets a faint underline. Saves as you type.
Item {
    id: root
    width: 1440; height: 900
    Tok { id: k }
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
                Text { Layout.fillWidth: true; text: "Global blacklist"; color: "#e4e8f0"; font.pixelSize: 19; font.weight: Font.Medium }
                Text { text: "Saved"; color: Theme.green; font.pixelSize: 12 }
            }
            Text { Layout.fillWidth: true; Layout.bottomMargin: 10; wrapMode: Text.Wrap
                   text: "Applies to all workspaces. One tag or rating per line; # starts a comment."
                   color: Theme.textMuted; font.pixelSize: Theme.fontSize }
            RuleEditor {
                id: ed
                focused: true
                caretLine: 8
                lines: [
                    { t: k.faint("# body horror") },
                    { t: k.g("gore") },
                    { t: k.g("blood") },
                    { t: k.g("blood") + " " + k.g("guro"), error: "Ignored: one tag per line" },
                    { t: k.neg(k.g("comic")), error: "Ignored: one tag per line" },
                    { t: k.a("artist_name") },
                    { t: k.m("photo_(medium)") },
                    { t: k.g("tentcles"), unknown: true },
                    { t: k.g("insec") }
                ]
            }
            RowLayout {
                Layout.fillWidth: true; Layout.topMargin: 16
                Item { Layout.fillWidth: true }
                PbButton { text: "Done"; variant: "primary" }
            }
        }
    }

    // autocomplete under the caret line (same look as the search field's suggestions)
    PopupSurface {
        x: dialog.x + 26 + 14 + 30
        y: dialog.y + 26 + 64 + 10 + 9 * 26 + 6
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
