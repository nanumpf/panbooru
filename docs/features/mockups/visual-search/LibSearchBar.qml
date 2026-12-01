import QtQuick
import QtQuick.Layouts
import Panbooru

// Variant of kit/SearchBar.qml for library pages (CollectionView: no save-search, no Posted
// filter) with a caret, a placeholder and an optional sort tint. `query` is plain text; `richQuery` (StyledText) overrides it.
// `trailing` is an optional item shown inside the field before the filter buttons.
Item {
    id: root
    property string query: ""
    property string richQuery: ""
    property bool focused: false
    property bool dirty: false
    property bool saved: false
    property bool floating: false
    property Component trailing: null
    property color borderOverride: "transparent"
    property bool showSave: false
    property bool caret: false
    property string placeholder: root.placeholder
    property bool sortActive: false
    property bool ratingActive: false
    readonly property alias field: shell
    implicitHeight: 44
    height: 44

    Rectangle {
        visible: root.floating
        x: -8; y: -4; width: parent.width + 16; height: parent.height + 8
        radius: Theme.radiusToolbar; color: "#1d222b"; border.width: 1; border.color: Theme.toolbarBorder
    }
    RowLayout {
        anchors.fill: parent
        spacing: 8
        IconButton { visible: root.showSave; iconName: "saved"; label: "Save search"; iconColor: root.saved ? Theme.blue : Theme.textMuted; active: root.saved }
        Rectangle {
            id: shell
            Layout.fillWidth: true; Layout.preferredHeight: 38
            radius: Theme.radiusField + 3
            color: Theme.fieldBg
            border.width: 1
            border.color: root.borderOverride.a > 0 ? root.borderOverride : root.focused ? Theme.focus : Theme.fieldBorder
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 14; anchors.rightMargin: 4
                spacing: 2
                Item {
                    Layout.fillWidth: true; Layout.fillHeight: true
                    Text {
                        id: qtext
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(parent.width, implicitWidth)
                        text: root.richQuery !== "" ? root.richQuery : (root.query !== "" ? root.query : root.placeholder)
                        textFormat: root.richQuery !== "" ? Text.StyledText : Text.PlainText
                        color: root.query === "" && root.richQuery === "" ? Theme.textFaint : Theme.text
                        font.pixelSize: 14; font.family: Theme.fontFamily
                        elide: Text.ElideRight
                    }
                    Rectangle { visible: root.caret; x: qtext.width + 1; anchors.verticalCenter: parent.verticalCenter
                                width: 1.5; height: 18; color: Theme.text }
                }
                Loader { sourceComponent: root.trailing; Layout.alignment: Qt.AlignVCenter }
                IconButton { iconName: "rating"; label: "Rating"; iconColor: root.ratingActive ? Theme.blue : Theme.text; iconSize: 17; implicitWidth: 30; implicitHeight: 30 }
                IconButton { iconName: "sort"; label: "Sort"; iconColor: root.sortActive ? Theme.blue : Theme.text; iconSize: 17; implicitWidth: 30; implicitHeight: 30 }
                IconButton { iconName: "image"; label: "Media type"; iconSize: 17; implicitWidth: 30; implicitHeight: 30 }
            }
        }
        Rectangle {
            Layout.preferredWidth: 78; Layout.preferredHeight: 38
            radius: Theme.radiusControl + 2; border.width: 1
            border.color: root.dirty ? "#7561c9" : Theme.fieldBorder
            color: root.dirty ? "#7561c9" : Theme.buttonBg
            Text { anchors.centerIn: parent; text: "Search"; color: root.dirty ? "#ffffff" : Theme.text
                   font.pixelSize: Theme.fontSize; font.weight: Font.Medium }
        }
        Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 22; color: Theme.separator }
        IconButton { iconName: "sliders"; label: "Gallery options" }
    }
}
