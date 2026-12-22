import QtQuick
import Panbooru

// Phone layout: the details and tag cards of the side panel in a bottom sheet.
BottomSheet {
    id: root

    property var post: null
    property var tagGroups: []
    property real fileSize: -1
    signal tagActivated(string tag, string mode, var anchor)
    signal openOriginalPost()
    signal openCopy(string id)

    Column {
        objectName: "detailsSheet"
        width: parent.width
        spacing: 8
        DetailsPanel {
            width: parent.width
            post: root.post
            fileSize: root.fileSize
            onOpenOriginalPost: root.openOriginalPost()
            onOpenCopy: id => root.openCopy(id)
        }
        TagPanel {
            width: parent.width
            groups: root.tagGroups
            visible: root.tagGroups.length > 0
            onTagActivated: (tag, mode, anchor) => root.tagActivated(tag, mode, anchor)
        }
    }
}
