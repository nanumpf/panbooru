import QtQuick
import Panbooru

// The booru menu of the search field: the Multi-Booru switch, a separator, then one row per usable
// booru (icon and name). Without `showSwitch` the rows alone; the menu closes when it goes.
// Without animation, unless it is `lively` (Popover).
//
// - `multi` off: the rows are one choice with a check mark on `current`; picking one closes the
//   menu and emits `picked`.
// - `multi` on: every row has its own check mark, unless it is in `leftOut`. A click emits
//   `leftOutToggled` and the menu stays; the last ticked booru can't be unticked. At a row's right:
//   the booru's result count, or for a failed one the slashed icon and Retry (`retried`), from
//   `states` (ExploreSearch.booruStates).
//
// The menu only reports; the switch and the check marks show what the owner sets. Up/Down move,
// Enter or Space acts, Right goes to a failed row's Retry and Left back, Escape closes and gives
// focus back to `opener` (Popover).
//
//   BooruMenu { boorus: BoorusController.usable; current: view.booru; onPicked: id => ... }
//   button.onClicked: menu.toggle(button)
Popover {
    id: root

    property alias boorus: list.boorus      // [{id, name, icon}]
    property alias showSwitch: list.showSwitch
    property alias current: list.current
    property alias multi: list.multi
    property alias leftOut: list.leftOut    // booru ids
    property alias states: list.states      // [{id, state, code, count}]
    /// The row keys act on: an index into `boorus`, or -1 for the switch.
    property alias currentIndex: list.currentIndex
    /// Keys act on the current row's Retry.
    property alias retryChosen: list.retryChosen
    signal picked(string id)
    signal multiToggled(bool on)
    signal leftOutToggled(string id, bool leftOut)
    signal retried(string id)

    objectName: "booruMenu"
    enter: lively ? livelyEnter : _none
    exit: lively ? livelyExit : _none
    readonly property Transition _none: Transition {}

    onAboutToShow: list.resetCurrent()
    onShowSwitchChanged: if (!showSwitch && opened) closeExplicit()

    BooruList {
        id: list
        onPicked: id => {
            root.closeExplicit();
            root.picked(id);
        }
        onMultiToggled: on => root.multiToggled(on)
        onLeftOutToggled: (id, leftOut) => root.leftOutToggled(id, leftOut)
        onRetried: id => root.retried(id)
    }
}
