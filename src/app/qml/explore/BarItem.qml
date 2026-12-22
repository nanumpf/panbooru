import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// A pinned filter in the search pill: icons only, showing the filter's value. The whole item is one
// button (`activated`); its dots and icons only show. Filled and outlined while the filter is
// changed. The tooltip is "<Filter>: <value>", for the blacklist `row.blacklistTooltip`.
Rectangle {
    id: root

    required property string key
    required property Item row       // the SearchRow
    property bool open: false        // its popover is open
    readonly property bool changed: row.filterChanged(key)
    readonly property string label: qsTr("%1: %2").arg(row.filterName(key)).arg(row.filterValue(key))
    readonly property bool richTip: key === "blacklist" && row.blacklistTooltip !== ""
    readonly property bool tipShown: area.containsMouse && !area.pressed
    signal activated()

    objectName: "barItem_" + key
    implicitWidth: Math.max(30, content.implicitWidth + 14)
    implicitHeight: 30
    radius: 15
    color: open ? Theme.popupActive : area.containsMouse ? Theme.buttonHover
         : changed ? "#232b39" : "transparent"
    border.width: changed ? 1 : 0
    border.color: "#46557a"
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: label
    Accessible.onPressAction: root.activated()
    Keys.onPressed: event => {
        switch (event.key) {
        case Qt.Key_Space:
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (!event.isAutoRepeat)
                root.activated();
            event.accepted = true;
            break;
        }
    }

    Loader {
        id: content
        anchors.centerIn: parent
        sourceComponent: {
            switch (root.key) {
            case "rating": return ratingContent;
            case "media": return mediaContent;
            case "posted": return postedContent;
            case "order": return orderContent;
            case "booru": return booruContent;
            case "blacklist": return blacklistContent;
            }
            return null;
        }
    }

    Component {
        id: ratingContent
        Item {
            implicitWidth: dots.x + dots.width
            implicitHeight: shield.height
            Icon { id: shield; objectName: "barIcon"; name: "rating"; size: 16 }
            RatingDots {
                id: dots
                x: shield.width + 5
                anchors.verticalCenter: parent.verticalCenter
                selected: root.row.draftRating
            }
        }
    }
    Component {
        id: mediaContent
        MediaToggles { selected: root.row.draftMedia }
    }
    Component {
        id: postedContent
        Icon { objectName: "barIcon"; name: "calendar"; size: 16; color: root.changed ? Theme.blue : Theme.text }
    }
    Component {
        id: orderContent
        OrderIcon { objectName: "barIcon"; iconName: root.row.orderIcon(root.row.draftSort); size: 16 }
    }
    Component {
        id: booruContent
        Item {
            implicitWidth: 16
            implicitHeight: 16
            Icon {
                objectName: "barIcon"
                visible: !root.row.showBooruChip
                name: "layers"
                size: 16
                color: root.row.multi ? Theme.blue : Theme.text
            }
            BooruIcon {
                visible: root.row.showBooruChip
                icon: root.row.booruEntry.icon || ""
                name: root.row.booruEntry.name || ""
            }
        }
    }
    Component {
        id: blacklistContent
        Icon { objectName: "barIcon"; name: root.row.blacklistState === "off" ? "eye-off" : "eye"; size: 16 }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onPressed: root.row.dismissed = true
        onClicked: root.activated()
    }
    FocusRing { baseRadius: root.radius; shown: root.activeFocus }

    PbToolTip {
        objectName: "barItemTip"
        text: root.label
        visible: root.tipShown && !root.richTip
    }
    ToolTip {
        visible: root.tipShown && root.richTip
        delay: 550
        timeout: -1
        padding: 0
        margins: 8
        contentItem: Text {
            leftPadding: 12; rightPadding: 12; topPadding: 8; bottomPadding: 8
            text: root.row.blacklistTooltip
            textFormat: Text.StyledText
            color: Theme.text
            lineHeight: 1.25
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }
        background: Rectangle {
            radius: 8
            color: "#f2181b21"
            border.width: 1
            border.color: Theme.popupBorder
        }
    }
}
