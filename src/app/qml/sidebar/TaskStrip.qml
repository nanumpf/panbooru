import QtQuick
import Panbooru

// The sidebar's task bar, bound to the Library singleton.
TaskBar {
    t: Library.tasks
    tone: Library.taskTone
    finished: Library.finishedImports
    handler: Library

    // Keeps the bar (and so this popover) up while it is open, even when the last task ends.
    Binding { target: Library; property: "taskPopoverOpen"; value: popover.visible }
}
