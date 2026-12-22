import QtQuick
import Panbooru

// The media filter as three icons in fixed places: images, animated images and videos; faint when
// not included. Display only (search bar), or with `interactive` each is a rounded square, filled
// when included, that emits `toggled`.
ChoiceStrip {
    id: root

    property var selected: []
    property int iconSize: interactive ? 17 : 15
    readonly property var icons: ["image", "play", "film"]
    signal toggled(string choice)

    choices: ["Images", "Animated images", "Videos"]
    choiceSize: interactive ? 28 : iconSize
    gap: interactive ? 2 : 6
    delegate: StripChoice {
        id: choice
        readonly property bool included: root.selected.indexOf(modelData) >= 0
        objectName: "mediaToggle"
        strip: root
        Accessible.role: Accessible.CheckBox
        Accessible.name: modelData
        Accessible.checked: included
        onActivated: root.toggled(modelData)

        Rectangle {
            anchors.fill: parent
            visible: root.interactive
            radius: 7
            color: choice.included ? Theme.popupActive : Qt.alpha(Theme.popupActive, 0)
            Behavior on color { ColorAnimation { duration: Motion.reduced ? 0 : 120; easing.type: Easing.OutQuint } }
        }
        Icon {
            anchors.centerIn: parent
            name: root.icons[choice.index]
            size: root.iconSize
            // Not included: Theme.textFaint raised to 3:1 on an open or hovered bar item.
            color: choice.included || choice.hovered ? Theme.text : "#848d9e"
            Behavior on color { ColorAnimation { duration: Motion.reduced ? 0 : 120; easing.type: Easing.OutQuint } }
        }
    }
}
