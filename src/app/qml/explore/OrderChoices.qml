import QtQuick
import Panbooru

// One icon per order, a single choice: `current` is filled, a click on any emits `picked`.
ChoiceStrip {
    id: root

    required property Item row      // the SearchRow
    property var sorts: []
    property string current
    signal picked(string sort)

    choices: sorts
    choiceSize: 28
    gap: 2
    interactive: true
    delegate: StripChoice {
        id: choice
        readonly property bool isCurrent: modelData === root.current
        objectName: "orderChoice"
        strip: root
        Accessible.role: Accessible.RadioButton
        Accessible.name: root.row.orderName(modelData)
        Accessible.checked: isCurrent
        onActivated: root.picked(modelData)

        Rectangle {
            anchors.fill: parent
            visible: choice.isCurrent
            radius: 7
            color: Theme.popupActive
        }
        Icon {
            anchors.centerIn: parent
            name: root.row.orderIcon(choice.modelData)
            size: 17
            color: choice.isCurrent || choice.hovered ? Theme.text : Theme.textMuted
        }
    }
}
