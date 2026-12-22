import QtQuick
import Panbooru

// One row of FilterList: the filter's icon, its name, its control (the row's children) and the pin
// that keeps the filter in the search bar. While `hoverName` is set it stands in for the name.
//
// `clickable`: a click anywhere but on the pin and the controls, Space and Enter emit `activated`.
// `expandable` adds a chevron, and `open` shows `section` below the header, both in one box with
// space around it. Everything that moves follows `spread`, 0 closed and 1 open.
//
// Keys: the header has the focus while the row is the current one; Right goes through the choices
// of `strip` to the pin, Left back, Tab from the header of an open row into its section.
Item {
    id: root

    required property string key
    required property Item row           // the SearchRow
    required property QtObject list      // the FilterList: whether the keyboard or the mouse leads,
                                         // and whether a section opens at once (`instant`)
    property string icon
    property string name
    property string hoverName
    property Item strip: null            // the ChoiceStrip among the controls
    property real controlMargin: 8       // from the control to the pin
    property bool expandable: false
    property bool clickable: expandable
    property bool open: false
    property Component section: null     // has takeFocus(), for Tab from the header
    property string tooltip              // StyledText
    /// Give a control `height: parent.height` to be hit in the whole row height.
    default property alias control: controlSlot.data
    signal activated()

    readonly property bool shown: row.filterKeys.indexOf(key) >= 0
    readonly property bool changed: row.filterChanged(key)
    readonly property bool pinned: Array.from(Prefs.searchPins).indexOf(key) >= 0
    readonly property real spread: slide.value
    readonly property real boxMargin: 6 * spread
    /// The room for a control next to the row's name.
    readonly property real controlMax: controlSlot.x + controlSlot.width - nameText.x
                                       - nameText.implicitWidth - 8

    /// Makes this the current row.
    function takeFocus() {
        header.forceActiveFocus(Qt.OtherFocusReason);
    }

    /// Whether `item` is in the section while that closes: it can still be seen, but not used.
    function isLeaving(item) {
        return !open && _inSection(item);
    }

    function _inSection(item) {
        while (item && item !== sectionClip)
            item = item.parent;
        return item === sectionClip;
    }

    onOpenChanged: {
        if (open)
            sectionLoader.active = true;
        else if (shown && _inSection(root.Window.activeFocusItem))
            takeFocus();
    }

    Spread {
        id: slide
        on: root.open
        instant: root.list.instant || !root.visible
    }

    Connections {
        target: root.strip
        function onKeyUsed() { root.list.keyUsed(); }
    }

    objectName: "filterRow_" + key
    visible: shown
    enabled: shown   // gives up the keyboard focus when it goes
    implicitHeight: header.height + sectionClip.height + 2 * boxMargin
    height: implicitHeight

    Rectangle {
        objectName: "filterBox"
        y: root.boxMargin
        width: parent.width
        height: header.height + sectionClip.height
        visible: root.spread > 0
        opacity: root.spread
        radius: 10
        color: "#262c38"
        border.width: 1
        border.color: Theme.popupBorder
    }

    Rectangle {
        id: header
        readonly property bool current: activeFocus || pin.activeFocus
                                        || (root.strip !== null && root.strip.focusedChoice !== null)
        objectName: "filterRowHeader"
        y: root.boxMargin
        width: parent.width
        height: 34
        radius: 10
        // Under the mouse the fill fades into the box of an open section, and back.
        color: root.list.keyboard ? (current ? Theme.popupHover : "transparent")
             : hover.hovered ? Qt.alpha(Theme.popupHover, 1 - root.spread) : "transparent"
        activeFocusOnTab: true
        Accessible.role: root.expandable ? Accessible.Button
                       : root.clickable ? Accessible.CheckBox : Accessible.Grouping
        Accessible.name: qsTr("%1: %2").arg(root.name).arg(root.row.filterValue(root.key))
        Accessible.description: !root.expandable ? "" : root.open ? qsTr("Expanded") : qsTr("Collapsed")
        Accessible.checkable: root.clickable && !root.expandable
        Accessible.checked: !root.changed
        Accessible.onPressAction: if (root.clickable) root.activated()
        Accessible.onToggleAction: if (root.clickable) root.activated()

        Keys.onPressed: event => {
            root.list.keyUsed();
            switch (event.key) {
            case Qt.Key_Right:
                if (activeFocus && root.strip)
                    root.strip.choiceAt(0).forceActiveFocus(Qt.TabFocusReason);
                else
                    pin.forceActiveFocus(Qt.TabFocusReason);
                break;
            case Qt.Key_Left:
                if (pin.activeFocus && root.strip)
                    root.strip.choiceAt(root.strip.choices.length - 1).forceActiveFocus(Qt.TabFocusReason);
                else
                    forceActiveFocus(Qt.TabFocusReason);
                break;
            case Qt.Key_Space:
            case Qt.Key_Return:
            case Qt.Key_Enter:
                if (root.clickable && !event.isAutoRepeat)
                    root.activated();
                break;
            case Qt.Key_Tab:
                // Said outright: Tab may only go to text fields (a macOS setting).
                if (!root.open || !activeFocus)
                    return;
                sectionLoader.item.takeFocus();
                break;
            default: return;
            }
            event.accepted = true;
        }

        HoverHandler { id: hover }
        MouseArea {
            id: area
            anchors.fill: parent
            enabled: root.clickable
            cursorShape: Qt.PointingHandCursor
            onClicked: {
                root.takeFocus();
                root.activated();
            }
        }

        Icon {
            id: rowIcon
            objectName: "filterRowIcon"
            x: 10
            y: (parent.height - height) / 2   // an anchor would round it
            name: root.icon
            size: 17
            color: root.changed ? Theme.blue : Theme.text
        }
        Text {
            id: nameText
            objectName: "filterRowName"
            textFormat: Text.PlainText
            anchors.left: rowIcon.right
            anchors.leftMargin: 10
            anchors.right: controlSlot.left
            anchors.rightMargin: 2   // "Date added" next to five orders needs the room
            anchors.verticalCenter: parent.verticalCenter
            elide: Text.ElideRight
            text: root.hoverName || root.name
            color: Theme.text
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
        }
        Item {
            id: controlSlot
            anchors.right: root.expandable ? chevron.left : pin.left
            anchors.rightMargin: root.expandable ? 6 : root.controlMargin
            width: childrenRect.width
            height: parent.height
        }
        Icon {
            id: chevron
            objectName: "filterChevron"
            visible: root.expandable
            anchors.right: pin.left
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            name: "chevron-down"
            size: 14
            color: Theme.textMuted
            rotation: 180 * root.spread
        }
        IconButton {
            id: pin
            objectName: "filterPin"
            anchors.right: parent.right
            anchors.rightMargin: 3
            y: 3
            implicitWidth: 28
            implicitHeight: 28
            cornerRadius: 7
            iconName: "pin"
            iconSize: 14
            iconColor: root.pinned ? Theme.blue : Theme.textMuted
            hoverFill: root.list.keyboard ? "transparent" : Theme.buttonHover
            showTooltip: !root.list.keyboard
            label: root.pinned ? qsTr("Remove from the search bar") : qsTr("Keep in the search bar")
            focusPolicy: Qt.NoFocus   // Right goes to it
            Accessible.name: qsTr("%1: keep in the search bar").arg(root.name)
            Accessible.checkable: true
            Accessible.checked: root.pinned
            onClicked: root.row.togglePin(root.key)
            Keys.onPressed: event => {
                root.list.keyUsed();
                if (event.key !== Qt.Key_Return && event.key !== Qt.Key_Enter)
                    return;
                if (!event.isAutoRepeat)
                    clicked();
                event.accepted = true;
            }
        }
        RichToolTip {
            objectName: "filterRowTip"
            text: root.tooltip
            visible: root.tooltip !== "" && !root.list.keyboard && hover.hovered && !area.pressed && !pin.hovered
        }
    }

    Item {
        id: sectionClip
        objectName: "filterSection"
        y: header.y + header.height
        width: parent.width
        // 4 px below the header, 10 px from the box on the other sides.
        height: root.section ? (sectionLoader.implicitHeight + 14) * root.spread : 0
        visible: root.spread > 0
        enabled: root.open || root.spread > 0   // disabled, its controls would turn pale at once
        clip: root.spread < 1   // open, focus rings may stick out
        Loader {
            id: sectionLoader
            x: 10
            y: 4
            width: parent.width - 20
            active: false   // built when first opened, then kept
            sourceComponent: root.section
        }
        // Closing, it takes no clicks; FilterList keeps the focus out.
        MouseArea {
            anchors.fill: parent
            visible: !root.open
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: wheel => wheel.accepted = true
        }
    }
}
