import QtQuick
import QtQuick.Layouts
import Panbooru

// The Multi-Booru switch, a separator, then one row per usable booru (icon and name). Without
// `showSwitch` the rows alone, or a line that says there are none. Takes keyboard focus. The
// content of BooruMenu, which documents how the rows behave; it only reports and leaves closing to
// whoever holds it. Call `resetCurrent()` when showing it, so that the keys start at the current
// choice.
ColumnLayout {
    id: root

    property var boorus: []      // [{id, name, icon}]
    property bool showSwitch: boorus.length >= 2
    property string current
    property bool multi: false
    property var leftOut: []     // booru ids
    property var states: []      // [{id, state, code, count}]
    /// The row keys act on: an index into `boorus`, or -1 for the switch.
    property int currentIndex: -1
    /// Keys act on the current row's Retry.
    property bool retryChosen: false
    /// The row under the pointer, -2 for none.
    property int hoveredIndex: -2
    /// The row under the pointer becomes the current one.
    property bool hoverSelects: true
    /// The row painted as the current one, -2 for none.
    property int highlightedIndex: currentIndex
    /// A key was pressed; emitted before it acts.
    signal keyUsed()
    signal picked(string id)
    signal multiToggled(bool on)
    signal leftOutToggled(string id, bool leftOut)
    signal retried(string id)

    function resetCurrent() {
        currentIndex = multi && showSwitch ? -1
                     : Math.max(0, boorus.findIndex(b => b.id === current));
    }

    function takeFocus() {
        forceActiveFocus(Qt.TabFocusReason);
    }

    /// The current row's item.
    function currentItem() {
        return currentIndex < 0 ? multiRow : rows.itemAt(currentIndex);
    }

    function _hover(index, hovered) {
        if (hovered)
            hoveredIndex = index;
        else if (hoveredIndex === index)
            hoveredIndex = -2;
        if (hovered && hoverSelects)
            currentIndex = index;
    }

    onCurrentIndexChanged: retryChosen = false
    onBoorusChanged: hoveredIndex = -2
    onHoverSelectsChanged: if (hoverSelects && hoveredIndex > -2) currentIndex = hoveredIndex

    function stateOf(id) {
        return (states || []).find(s => s.id === id) || null;
    }

    function isTicked(id) {
        return (leftOut || []).indexOf(id) < 0;
    }

    function hasFailed(id) {
        const s = multi ? stateOf(id) : null;
        return s !== null && s.state === "failed";
    }

    function countText(id) {
        const s = multi ? stateOf(id) : null;
        return s && s.state !== "loading" && s.state !== "failed" && s.count >= 0
            ? Number(s.count).toLocaleString(Qt.locale("en_US"), "f", 0) : "";
    }

    function _step(dir) {
        const first = showSwitch ? -1 : 0;
        const n = boorus.length - first;
        if (n > 0)
            currentIndex = first + (currentIndex - first + dir + n) % n;
        retryChosen = false;
    }

    function activate(index) {
        if (index < 0) {
            if (showSwitch)
                multiToggled(!multi);
            return;
        }
        const b = boorus[index];
        if (!b)
            return;
        if (!multi) {
            picked(b.id);
            return;
        }
        const ticked = isTicked(b.id);
        if (ticked && !boorus.some(o => o.id !== b.id && isTicked(o.id)))
            return;
        leftOutToggled(b.id, ticked);
    }

    function _activateCurrent() {
        const b = boorus[currentIndex];
        if (retryChosen && b && hasFailed(b.id))
            retried(b.id);
        else
            activate(currentIndex);
    }

    spacing: 0
    focus: true

    Keys.onPressed: event => {
        root.keyUsed();
        switch (event.key) {
        case Qt.Key_Down: root._step(1); break;
        case Qt.Key_Up: root._step(-1); break;
        case Qt.Key_Home: root.currentIndex = root.showSwitch ? -1 : 0; break;
        case Qt.Key_End: root.currentIndex = root.boorus.length - 1; break;
        case Qt.Key_Right:
            root.retryChosen = root.currentIndex >= 0 && root.currentIndex < root.boorus.length
                               && root.hasFailed(root.boorus[root.currentIndex].id);
            break;
        case Qt.Key_Left: root.retryChosen = false; break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Space:
            if (!event.isAutoRepeat)
                root._activateCurrent();
            break;
        default: return;
        }
        event.accepted = true;
    }

    Rectangle {
        id: multiRow
        objectName: "multiRow"
        visible: root.showSwitch
        Layout.fillWidth: true
        implicitWidth: Math.max(190, multiLayout.implicitWidth + 18)
        implicitHeight: Math.max(Theme.menuRowHeight, Theme.touchTarget)
        radius: Theme.radiusMenuItem
        color: root.highlightedIndex === -1 ? Theme.popupHover : "transparent"

        HoverHandler { onHoveredChanged: root._hover(-1, hovered) }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: root.activate(-1)
        }
        RowLayout {
            id: multiLayout
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 6
            spacing: 9
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: qsTr("Multi-Booru")
                color: Theme.text
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
            PbSwitch {
                objectName: "multiSwitch"
                animated: false
                focusPolicy: Qt.NoFocus
                checked: root.multi
                Accessible.name: qsTr("Multi-Booru")
                Accessible.onToggleAction: root.activate(-1)   // the default sets `checked`
                onToggled: {
                    checked = Qt.binding(() => root.multi);
                    root.activate(-1);
                }
            }
        }
    }

    Rectangle {
        objectName: "multiSeparator"
        visible: root.showSwitch && root.boorus.length > 0
        Layout.fillWidth: true
        Layout.topMargin: 5
        Layout.bottomMargin: 5
        Layout.leftMargin: 4
        Layout.rightMargin: 4
        implicitHeight: 1
        color: Theme.separator
    }

    Text {
        objectName: "noBooru"
        visible: root.boorus.length === 0 && !root.showSwitch
        Layout.fillWidth: true
        Layout.preferredWidth: Math.max(190, implicitWidth)
        Layout.preferredHeight: Theme.menuRowHeight
        leftPadding: 8
        rightPadding: 8
        verticalAlignment: Text.AlignVCenter
        text: qsTr("No booru available")
        color: Theme.textMuted
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
    }

    Repeater {
        id: rows
        model: root.boorus
        delegate: Rectangle {
            id: row
            required property var modelData
            required property int index
            readonly property bool isCurrent: root.multi ? root.isTicked(modelData.id)
                                                         : modelData.id === root.current
            readonly property bool failed: root.hasFailed(modelData.id)
            objectName: "booruRow"
            Layout.fillWidth: true
            implicitWidth: Math.max(190, rowLayout.implicitWidth + 18)
            implicitHeight: Math.max(Theme.menuRowHeight, Theme.touchTarget)
            radius: Theme.radiusMenuItem
            color: root.highlightedIndex === index ? Theme.popupHover : "transparent"
            Accessible.role: Accessible.MenuItem
            Accessible.name: modelData.name
            Accessible.checkable: true
            Accessible.checked: isCurrent

            HoverHandler { onHoveredChanged: root._hover(row.index, hovered) }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.activate(row.index)
            }

            RowLayout {
                id: rowLayout
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: row.failed ? 4 : 10
                spacing: 9
                Item {
                    implicitWidth: 14
                    implicitHeight: 14
                    Icon {
                        objectName: "booruCheck"
                        visible: row.isCurrent
                        name: "check"
                        size: 14
                        color: Theme.blue
                    }
                }
                BooruIcon {
                    icon: row.modelData.icon || ""
                    name: row.modelData.name
                }
                Text {
                    objectName: "booruName"
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: row.modelData.name
                    color: Theme.text
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                    elide: Text.ElideRight
                }
                Text {
                    objectName: "booruCount"
                    visible: text !== ""
                    textFormat: Text.PlainText
                    text: root.countText(row.modelData.id)
                    color: Theme.textMuted
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                }
                BooruIcon {
                    objectName: "booruFailed"
                    visible: row.failed
                    failed: true
                    icon: row.modelData.icon || ""
                    name: row.modelData.name
                }
                PbButton {
                    id: retryButton
                    objectName: "booruRetry"
                    visible: row.failed
                    text: qsTr("Retry")
                    implicitHeight: Math.max(24, Theme.touchTarget)
                    leftPadding: 10
                    rightPadding: 10
                    focusPolicy: Qt.NoFocus
                    onClicked: root.retried(row.modelData.id)
                    FocusRing { shown: root.retryChosen && root.currentIndex === row.index }
                }
            }
        }
    }
}
