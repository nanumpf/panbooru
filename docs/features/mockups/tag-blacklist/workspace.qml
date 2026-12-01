import QtQuick
import QtQuick.Layouts
import Panbooru

// "Edit for Main" (Settings > Blacklist, or the workspace picker's row menu): the workspace
// override. Global rules can be turned off one by one; extra rules apply only here. Saves as you go.
Item {
    width: 1440; height: 900
    Tok { id: k }
    SettingsShell {
        sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Library", "Blacklist", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
        active: "Blacklist"
        SettingSection { title: "Blacklist" }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim }

    PopupSurface {
        anchors.centerIn: parent
        width: 560; height: dcol.implicitHeight + 52
        radius: Theme.radiusDialog; color: Theme.dialogBg; border.color: Theme.dialogBorder; shadowStrength: 0.6
        ColumnLayout {
            id: dcol
            x: 26; y: 26; width: parent.width - 52
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Text { Layout.fillWidth: true; text: "Blacklist in Main"; color: "#e4e8f0"; font.pixelSize: 19; font.weight: Font.Medium }
            }
            Text { Layout.fillWidth: true; Layout.bottomMargin: 8; wrapMode: Text.Wrap
                   text: "Applies only while Main is open. Other workspaces keep the global list."
                   color: Theme.textMuted; font.pixelSize: Theme.fontSize }
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 40
                Text { Layout.fillWidth: true; text: "Use the global blacklist"; color: Theme.text; font.pixelSize: Theme.fontSize }
                PbSwitch { checked: true }
            }
            Rectangle {
                Layout.fillWidth: true; Layout.preferredHeight: gcol.implicitHeight + 12
                radius: 10; color: "#08ffffff"
                Column {
                    id: gcol
                    x: 8; y: 6; width: parent.width - 16
                    Repeater {
                        model: [
                            { t: k.g("spider"), on: true },
                            { t: k.g("blood") + " " + k.neg(k.g("comic")), on: true },
                            { t: k.a("artist_name"), on: true },
                            { t: k.m("photo_(medium)"), on: false },
                            { t: k.r("questionable") + " " + k.g("feet"), on: true }
                        ]
                        RowLayout {
                            required property var modelData
                            width: gcol.width; height: 34
                            PbCheckBox { checked: modelData.on }
                            Text { Layout.fillWidth: true; text: modelData.t; textFormat: Text.StyledText; font.pixelSize: 13; opacity: modelData.on ? 1 : 0.45 }
                            Text { visible: !modelData.on; text: "Off in Main"; color: Theme.textFaint; font.pixelSize: 11; rightPadding: 6 }
                        }
                    }
                }
            }
            Text { Layout.topMargin: 16; text: "Only in Main"; color: Theme.text; font.pixelSize: Theme.fontSize }
            RuleEditor {
                lines: [ k.ch("character_name"), k.g("cosplay") + " " + k.m("photo_(medium)") ]
                counts: ["", ""]
            }
            RowLayout {
                Layout.fillWidth: true; Layout.topMargin: 16
                Text { Layout.fillWidth: true; text: "Saved"; color: Theme.green; font.pixelSize: 12 }
                PbButton { text: "Done"; variant: "primary" }
            }
        }
    }
}
