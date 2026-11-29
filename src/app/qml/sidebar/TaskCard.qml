import QtQuick
import QtQuick.Layouts
import Panbooru

// One task in the popover. percent: 0..100 determinate, -1 indeterminate, -2 no meter.
//
// Live numbers never move the layout: every figure uses tabular digits, the state text sits in a
// right-aligned slot as wide as "100%", and `detail` / `detailEnd` share one line that elides
// instead of wrapping. Text that wraps (`note`, `error`) must not change while the task runs.
Rectangle {
    id: root
    property string icon
    property string title
    property string stateText
    property string tone: "running"     // running | paused | failed | done
    property real percent: -2
    property string detail              // live, one line, left
    property string detailEnd           // live, one line, right (e.g. a transfer rate)
    property string note                // static, wraps
    property string error
    property string errorTail
    property var actions: []
    signal action(string id)

    readonly property color toneColor: tone === "failed" ? Theme.red
                                       : tone === "done" ? Theme.green
                                       : tone === "paused" ? Theme.textFaint : Theme.textMuted
    readonly property var tabular: ({ "tnum": 1 })

    implicitHeight: col.implicitHeight + 20
    radius: 9
    color: tone === "failed" ? "#14e07a86" : "#08ffffff"
    border.width: tone === "failed" ? 1 : 0
    border.color: "#24e07a86"

    TextMetrics {
        id: slot
        font.pixelSize: 11
        font.features: root.tabular
        text: "100%"
    }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            visible: root.title !== ""
            spacing: 7
            Icon {
                visible: root.icon !== ""
                name: root.icon
                size: 13
                color: root.tone === "failed" ? Theme.red : root.tone === "done" ? Theme.green : "#b4bccb"
                Layout.alignment: Qt.AlignVCenter
            }
            Text {
                Layout.fillWidth: true
                text: root.title
                color: "#dfe3ea"
                font.pixelSize: 12
                font.weight: Font.Medium
                font.features: root.tabular
                elide: Text.ElideRight
            }
            Text {
                Layout.minimumWidth: Math.ceil(slot.advanceWidth)
                horizontalAlignment: Text.AlignRight
                text: root.stateText
                color: root.toneColor
                font.pixelSize: 11
                font.features: root.tabular
            }
        }
        TaskMeter {
            Layout.fillWidth: true
            Layout.topMargin: 1
            Layout.bottomMargin: 1
            visible: root.percent > -2
            tone: root.tone
            percent: root.percent
            indeterminate: root.percent < 0 && root.tone === "running"
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.error === "" && (root.detail !== "" || root.detailEnd !== "")
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: root.detail
                color: Theme.textMuted
                font.pixelSize: 11
                font.features: root.tabular
                elide: Text.ElideRight
            }
            Text {
                visible: root.detailEnd !== ""
                text: root.detailEnd
                color: Theme.textFaint
                font.pixelSize: 11
                font.features: root.tabular
            }
        }
        Text {
            Layout.fillWidth: true
            visible: root.error === "" && root.note !== ""
            text: root.note
            color: Theme.textFaint
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
        Text {
            Layout.fillWidth: true
            visible: root.error !== ""
            text: root.error + (root.errorTail !== "" ? "\n" + root.errorTail : "")
            color: Theme.red
            font.pixelSize: 11
            font.features: root.tabular
            wrapMode: Text.Wrap
            lineHeight: 1.1
        }
        RowLayout {
            visible: root.actions.length > 0
            Layout.topMargin: 2
            spacing: 4
            Repeater {
                model: root.actions
                delegate: TaskButton {
                    required property var modelData
                    text: modelData.label
                    quiet: modelData.quiet === true
                    onClicked: root.action(modelData.id)
                }
            }
        }
    }
}
