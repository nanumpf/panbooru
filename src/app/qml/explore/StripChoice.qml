import QtQuick
import Panbooru

// One choice of a ChoiceStrip: its children are what it looks like. A click, Space or Enter emits
// `activated`; Left and Right move the keyboard focus to its neighbours. Set the accessible role,
// name and checked state where it is used.
Item {
    id: root

    required property int index
    required property string modelData
    required property Item strip     // the ChoiceStrip
    property real focusRadius: 7
    readonly property bool hovered: area.containsMouse
    signal activated()

    function _focusNeighbour(event, step) {
        const next = strip.choiceAt(index + step);
        if (next)
            next.forceActiveFocus(Qt.TabFocusReason);
        event.accepted = next !== null;
    }

    x: index * (strip.choiceSize + strip.gap)
    y: (strip.height - height) / 2
    width: strip.choiceSize
    height: strip.choiceSize
    activeFocusOnTab: strip.interactive
    Accessible.checkable: true
    Accessible.focusable: strip.interactive
    Accessible.onPressAction: if (strip.interactive) root.activated()
    Accessible.onToggleAction: if (strip.interactive) root.activated()

    onHoveredChanged: {
        if (hovered)
            strip.hoveredChoice = root;
        else if (strip.hoveredChoice === root)
            strip.hoveredChoice = null;
    }
    onActiveFocusChanged: {
        if (activeFocus)
            strip.focusedChoice = root;
        else if (strip.focusedChoice === root)
            strip.focusedChoice = null;
    }

    Keys.onPressed: event => {
        strip.keyUsed();
        switch (event.key) {
        case Qt.Key_Left: root._focusNeighbour(event, -1); break;
        case Qt.Key_Right: root._focusNeighbour(event, 1); break;
        case Qt.Key_Space:
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (!event.isAutoRepeat)
                root.activated();
            event.accepted = true;
            break;
        }
    }

    MouseArea {
        id: area
        visible: root.strip.interactive
        x: -root.strip.gap / 2
        y: -root.y
        width: root.width + root.strip.gap
        height: root.strip.height
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.activated()
    }
    FocusRing { baseRadius: root.focusRadius; shown: root.activeFocus }
}
