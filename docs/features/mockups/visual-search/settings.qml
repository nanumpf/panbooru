import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Settings > Visual search while the first index runs, with the task strip (sidebar bottom) and
// its popover open. Same Section / SettingRow look as pages/SettingsPage.qml.
AppFrame {
    id: app
    VsSidebar {
        parent: app.sidebar.parent; height: parent.height
        page: "settings"
        views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "scenery sky", icon: "search" } ]
        task: ({ percent: 65, caption: qsTr("Indexing images · 8,412 of 12,960") })
    }

    component SettingRow: Item {
        id: sr
        property string label
        property string hint
        property color hintColor: Theme.textMuted
        default property alias control: holder.data
        Layout.fillWidth: true
        implicitHeight: Math.max(44, textCol.implicitHeight + 16)
        Column {
            id: textCol
            anchors.left: parent.left; anchors.right: holder.left; anchors.rightMargin: 16
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text { width: parent.width; text: sr.label; color: Theme.text; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap }
            Text { width: parent.width; visible: sr.hint !== ""; text: sr.hint; color: sr.hintColor; font.pixelSize: 11; wrapMode: Text.Wrap }
        }
        Item { id: holder; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
               width: childrenRect.width; height: childrenRect.height }
    }

    Item {
        anchors.fill: parent
        // header
        Text { x: 32; y: 20; text: qsTr("Settings"); color: Theme.text; font.pixelSize: 22; font.weight: Font.DemiBold }
        PbTextField { x: parent.width - 32 - 260; y: 16; width: 260; leadingIcon: "search"; placeholderText: qsTr("Search settings") }
        // nav
        Item {
            x: 24; y: 68; width: 180
            Rectangle { y: 64; width: parent.width; height: 32; radius: 8; color: "#252a35" }
            Column {
                Repeater {
                    model: ["Appearance", "Gallery", "Visual search", "Viewer", "Playback", "Downloads", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
                    Item { required property string modelData; required property int index
                        width: 180; height: 32
                        Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: modelData
                               color: index === 2 ? "#f1f1f7" : "#a5a9b4"; font.pixelSize: Theme.fontSize } }
                }
            }
        }
        // content
        Item {
            x: 24 + 180 + 28; y: 68
            width: Math.min(parent.width - x - 24, 720)
            Text { y: 8; text: qsTr("Visual search"); color: "#e4e8f0"; font.pixelSize: 18; font.weight: Font.Medium }
            Rectangle { y: 44; width: parent.width; height: 1; color: Theme.separator; opacity: 0.6 }
            ColumnLayout {
                y: 58; width: parent.width
                spacing: 4
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Finds images by what they look like: similar images, search by description, album suggestions. The model runs on this computer; images never leave it.")
                    color: Theme.textMuted; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap; lineHeight: 1.35
                }
                SettingRow {
                    label: qsTr("Visual search")
                    hint: qsTr("Indexes new library images as they are saved")
                    PbSwitch { checked: true }
                }
                SettingRow {
                    label: qsTr("Model")
                    hint: qsTr("SigLIP understands descriptions. WD tagger is stronger on anime look-alikes, no descriptions. Changing re-indexes")
                    PbComboBox { implicitWidth: 210; model: [qsTr("SigLIP base · 300 MB"), qsTr("WD tagger · 380 MB")] }
                }
                SettingRow {
                    label: qsTr("Index")
                    hint: qsTr("8,412 of 12,960 images · about 6 minutes left")
                    RowLayout {
                        spacing: 10
                        PbProgressBar { implicitWidth: 160; value: 0.65 }
                        PbButton { text: qsTr("Pause"); implicitHeight: 30 }
                    }
                }
                SettingRow {
                    label: qsTr("Album suggestions")
                    hint: qsTr("Marks the closest album in the album picker and after favoriting")
                    PbSwitch { checked: true }
                }
                SettingRow {
                    label: qsTr("Disk used")
                    hint: qsTr("Model 300 MB · index 20 MB")
                    RowLayout {
                        spacing: 6
                        PbButton { text: qsTr("Re-index"); variant: "quiet" }
                        PbButton { text: qsTr("Remove"); variant: "quiet"; iconName: "trash" }
                    }
                }
            }
        }
    }

    // Task popover above the strip.
    PopupSurface {
        parent: app.sidebar.parent; z: 10
        x: 10; y: 900 - 44 - 8 - height
        width: 320; height: tl.implicitHeight + 12
        ColumnLayout {
            id: tl
            x: 6; y: 6; width: parent.width - 12
            spacing: 6
            TaskCard {
                Layout.fillWidth: true
                icon: "image"; title: qsTr("Indexing images"); stateText: "65%"
                percent: 65
                detail: qsTr("8,412 of 12,960"); detailEnd: qsTr("~6 min left")
                note: qsTr("Runs while Panbooru is open. Search uses what is indexed so far.")
                actions: [ { id: "pause", label: qsTr("Pause") }, { id: "cancel", label: qsTr("Stop"), quiet: true } ]
            }
            TaskCard {
                Layout.fillWidth: true
                icon: "download"; title: qsTr("Visual search model"); stateText: qsTr("Done"); tone: "done"
                percent: 100
                detail: qsTr("300 MB, verified")
            }
        }
    }
}
