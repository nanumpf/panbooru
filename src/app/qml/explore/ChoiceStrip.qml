import QtQuick
import Panbooru

// Choices side by side in fixed places: the base of RatingDots, MediaToggles and OrderChoices.
// Each choice is a StripChoice (`delegate`), `choiceSize` wide and high, `gap` apart, centred in
// the strip's height.
//
// `interactive`: the choices take clicks, hover and keyboard focus. Their hit areas touch, with
// the boundary halfway between two choices, and are as high as the strip, so give it the height of
// the row it stands in. Otherwise it only shows, and clicks go to what is under it.
Item {
    id: root

    property var choices: []
    property real choiceSize: 28
    property real gap: 0
    property bool interactive: false
    property alias delegate: repeater.delegate

    property Item hoveredChoice: null    // set by StripChoice
    property Item focusedChoice: null
    /// The choice under the pointer, else the one with keyboard focus; "" when there is none.
    readonly property string hoveredName: hoveredChoice ? hoveredChoice.modelData
                                        : focusedChoice ? focusedChoice.modelData : ""

    /// A key was pressed on a choice.
    signal keyUsed()

    function choiceAt(index) {
        return repeater.itemAt(index);
    }

    implicitWidth: choices.length * choiceSize + Math.max(0, choices.length - 1) * gap
    implicitHeight: choiceSize

    Repeater {
        id: repeater
        model: root.choices
    }
}
