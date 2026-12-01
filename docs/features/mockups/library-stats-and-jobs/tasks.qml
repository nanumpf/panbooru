import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Tasks page: the full job list behind the sidebar task strip. Running and queued work on top,
// failures with their reason and Retry / Dismiss, then the last 7 days of finished tasks.
Frame {
    id: frame
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]
    sidebar.footer: TaskBar {
        width: parent.width
        t: ({ percent: 38, caption: "3 tasks running · 4 failed" })
        tone: "failed"
    }

    component SectionHead: RowLayout {
        property string title; property string count
        default property alias extra: tail.data
        Layout.fillWidth: true; Layout.topMargin: 26; Layout.bottomMargin: 8
        Layout.preferredHeight: 26
        spacing: 8
        Text { text: parent.title; color: "#e4e8f0"; font.pixelSize: 15; font.weight: Font.Medium }
        Text { text: parent.count; color: Theme.textFaint; font.pixelSize: 13; font.features: { "tnum": 1 } }
        Item { Layout.fillWidth: true }
        Row { id: tail; spacing: 4 }
    }
    component Line: Rectangle {
        id: ln
        property string icon: "alert"
        property color tint: Theme.red
        property string title; property string reason; property string when
        property real hue: -1
        property var actions: []
        Layout.fillWidth: true; Layout.preferredHeight: 52
        radius: 9; color: "#08ffffff"
        RowLayout {
            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
            spacing: 12
            Item {
                Layout.preferredWidth: 34; Layout.preferredHeight: 34
                Tile { visible: ln.hue >= 0; anchors.fill: parent; radius: 8; hue: Math.max(0, ln.hue); seed: 4 }
                Icon { visible: ln.hue < 0; anchors.centerIn: parent; name: ln.icon; size: 15; color: ln.tint }
            }
            Column {
                Layout.fillWidth: true; spacing: 3
                Text { text: ln.title; color: "#dfe3ea"; font.pixelSize: 12; font.weight: Font.Medium }
                Text { width: parent.width; text: ln.reason; color: ln.tint === Theme.red ? Theme.red : Theme.textMuted; font.pixelSize: 11; elide: Text.ElideRight }
            }
            Text { text: ln.when; color: Theme.textFaint; font.pixelSize: 11 }
            Row {
                spacing: 4
                Repeater { model: ln.actions; TaskButton { required property var modelData; text: modelData.l; quiet: !!modelData.q } }
            }
        }
    }

    Item {
        width: parent.width; height: 68
        Text { x: 32; anchors.verticalCenter: parent.verticalCenter; text: "Tasks"; color: Theme.text; font.pixelSize: 22; font.weight: Font.DemiBold }
        Row {
            x: 32 + 820 - width + 6; anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            PbButton { text: "Pause imports"; variant: "quiet" }
        }
    }

    Flickable {
        x: 32; y: 60; width: 820; height: 840
        contentHeight: col.implicitHeight
        interactive: false
        ColumnLayout {
            id: col
            width: parent.width
            spacing: 6

            SectionHead { title: "Running"; count: "3"; Layout.topMargin: 6 }
            TaskCard {
                Layout.fillWidth: true
                icon: "book-image"; title: "Add to Wallpapers"; stateText: "62%"; percent: 62
                detail: "1,240 of 2,000 checked · 318 posts added"
                actions: [{ id: "pause", label: "Pause" }, { id: "cancel", label: "Cancel", quiet: true }]
            }
            TaskCard {
                Layout.fillWidth: true
                icon: "retry"; title: "Refresh metadata · Library"; stateText: "13%"; percent: 13
                detail: "1,312 of 9,842 checked · 41 updated · 2 deleted on Gelbooru"
                detailEnd: "about 12 min left"
                actions: [{ id: "pause", label: "Pause" }, { id: "cancel", label: "Cancel", quiet: true }]
            }
            TaskCard {
                Layout.fillWidth: true
                icon: "download"; title: "Original downloads"; stateText: "41%"; percent: 41
                detail: "86.2 MB of 210 MB · 14 files left"; detailEnd: "4.8 MB/s"
                actions: [{ id: "cancel", label: "Cancel", quiet: true }]
            }

            SectionHead {
                title: "Failed"; count: "4"
                TaskButton { text: "Retry all" }
                TaskButton { text: "Dismiss all"; quiet: true }
            }
            Line { hue: 0.6; title: "Original download"; reason: "Gelbooru no longer has this file."; when: "2 h ago"
                   actions: [{ l: "Dismiss", q: true }] }
            Line { hue: 0.1; title: "Original download"; reason: "The connection timed out after 3 tries."; when: "2 h ago"
                   actions: [{ l: "Retry" }, { l: "Dismiss", q: true }] }
            Line { hue: 0.35; title: "Original download"; reason: "The file did not match its checksum."; when: "Yesterday"
                   actions: [{ l: "Retry" }, { l: "Dismiss", q: true }] }
            Line { icon: "heart"; title: "Gelbooru favorites"; reason: "Gelbooru rejected the request. Check the API key."; when: "Yesterday"
                   actions: [{ l: "Retry" }, { l: "Dismiss", q: true }] }

            SectionHead { title: "Finished"; count: "Last 7 days" }
            Line { icon: "check"; tint: Theme.green; title: "Refresh metadata · Sketches"; reason: "412 checked · 37 updated · 1 deleted on Gelbooru · 3 to review"; when: "Today 09:12"
                   actions: [{ l: "Review" }] }
            Line { icon: "check"; tint: Theme.green; title: "Add to Scenery"; reason: "1,104 posts added"; when: "Mon" }
            Line { icon: "check"; tint: Theme.green; title: "Back up library"; reason: "18.4 GB copied"; when: "Sun" }
        }
    }
}
