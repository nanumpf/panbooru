import QtQuick
import Panbooru

// The sidebar's task bar, bound to the Library singleton.
TaskBar {
    t: Library.tasks
    tone: Library.taskTone
    finished: Library.finishedImports
    handler: Library
}
