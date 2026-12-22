import QtQuick
import Panbooru

// The rating filter as four dots in fixed places, General to Explicit: filled when included, a ring
// when not. Display only (search bar), or with `interactive` each dot emits `toggled`.
ChoiceStrip {
    id: root

    property var selected: []
    property int dot: 7
    readonly property var colors: [Theme.green, Theme.yellow, "#e8935a", Theme.red]
    signal toggled(string choice)

    choices: ["General", "Sensitive", "Questionable", "Explicit"]
    choiceSize: dot
    gap: 3
    delegate: StripChoice {
        id: choice
        readonly property color tone: root.colors[index]
        readonly property bool included: root.selected.indexOf(modelData) >= 0
        objectName: "ratingDot"
        strip: root
        focusRadius: root.dot / 2
        Accessible.role: Accessible.CheckBox
        Accessible.name: modelData
        Accessible.checked: included
        onActivated: root.toggled(modelData)

        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: choice.included ? choice.tone : Qt.alpha(choice.tone, 0)
            border.width: 1.5
            // The faintest ring that keeps every tone at 3:1, also on an open or hovered bar item.
            border.color: choice.included ? choice.tone : Qt.alpha(choice.tone, 0.8)
            Behavior on color { ColorAnimation { duration: Motion.reduced ? 0 : 120; easing.type: Easing.OutQuint } }
            Behavior on border.color { ColorAnimation { duration: Motion.reduced ? 0 : 120; easing.type: Easing.OutQuint } }
        }
    }
}
