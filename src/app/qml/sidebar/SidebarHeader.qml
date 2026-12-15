import QtQuick
import Panbooru

// A sidebar section header on the icon column: small caps label, an optional count, and, when
// `linked`, a chevron that shows on hover and a click that opens the section's page.
FocusScope {
    id: root

    property string text
    property int count: -1                // -1 hides the count
    property bool linked: false
    property bool active: false           // the section's page is open
    property string linkLabel: text
    readonly property bool hovered: hover.hovered

    signal activated()

    implicitHeight: 20
    activeFocusOnTab: linked
    Accessible.role: linked ? Accessible.Button : Accessible.Heading
    Accessible.name: linked ? linkLabel : text
    Accessible.onPressAction: if (linked) root.activated()
    Keys.onReturnPressed: if (linked) root.activated()
    Keys.onEnterPressed: if (linked) root.activated()
    Keys.onSpacePressed: if (linked) root.activated()

    readonly property color tone: root.active || (root.linked && (hover.hovered || root.visualFocus))
                                  ? "#c4c7d0" : "#7a8090"

    Row {
        id: row
        x: Theme.navIconX
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            color: root.tone
            font.pixelSize: 11
            font.family: Theme.fontFamily
            font.weight: Font.DemiBold
            font.letterSpacing: 0.8
        }
        Text {
            visible: root.count >= 0
            anchors.verticalCenter: parent.verticalCenter
            text: root.count
            color: "#5b6170"
            font.pixelSize: 11
            font.family: Theme.fontFamily
        }
        Icon {
            visible: root.linked && (hover.hovered || root.visualFocus)
            anchors.verticalCenter: parent.verticalCenter
            name: "chevron-right"
            size: 12
            color: root.tone
        }
    }

    readonly property bool visualFocus: activeFocus && focusReason !== Qt.MouseFocusReason
    property int focusReason: Qt.OtherFocusReason
    onActiveFocusChanged: if (!activeFocus) focusReason = Qt.OtherFocusReason
    FocusRing { shown: root.visualFocus; baseRadius: 4 }

    MouseArea {
        enabled: root.linked
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onPressed: root.focusReason = Qt.MouseFocusReason
        onClicked: root.activated()
    }
    HoverHandler { id: hover; enabled: root.linked }
}
