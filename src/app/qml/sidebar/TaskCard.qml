import QtQuick
import QtQuick.Layouts
import Panbooru

// One task in the popover. percent: 0..100 determinate, -1 indeterminate, -2 no meter.
Rectangle {
    id: root
    property string title
    property string stateText
    property string tone: "running"
    property real percent: -2
    property string detail
    property string error
    property string errorTail
    property var actions: []
    signal action(string id)

    implicitHeight: col.implicitHeight + 20
    radius: 9
    color: tone === "failed" ? "#14e07a86" : "#08ffffff"

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: 10
        spacing: 7
        RowLayout {
            Layout.fillWidth: true
            visible: root.title !== ""
            Text {
                Layout.fillWidth: true
                text: root.title
                color: "#dfe3ea"
                font.pixelSize: 12
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Text {
                text: root.stateText
                color: root.tone === "failed" ? "#e07a86" : root.tone === "done" ? "#86ba96" : "#8d98ac"
                font.pixelSize: 11
            }
        }
        TaskMeter {
            Layout.fillWidth: true
            visible: root.percent > -2
            tone: root.tone
            percent: root.percent
            indeterminate: root.percent < 0 && root.tone === "running"
        }
        Text {
            Layout.fillWidth: true
            visible: root.error !== "" || root.detail !== ""
            text: (root.error !== "" ? root.error + (root.errorTail !== "" ? "\n" + root.errorTail : "") : root.detail)
            color: root.error !== "" ? "#e07a86" : "#8d98ac"
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
        RowLayout {
            visible: root.actions.length > 0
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
