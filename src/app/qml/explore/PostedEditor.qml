import QtQuick
import QtQuick.Layouts
import Panbooru

// The posted-date filter: quick ranges, From, To and a summary. It edits the draft dates of `row`
// (the SearchRow), and Enter in a field or the Search button submits it. Set `width`. Left and
// Right go through the quick ranges, Space and Enter pick one.
ColumnLayout {
    id: root

    required property Item row      // the SearchRow
    property bool showTitle: true
    property bool showSearch: true  // the Clear dates / Search button row
    /// Clear dates stands at the right of the summary, so that it takes no height of its own.
    property bool clearInSummary: false
    /// The quick ranges and Clear dates fill under the pointer.
    property bool hoverShown: true
    /// `row` was told to search, by Enter or the Search button.
    signal submitted()
    /// A key was pressed in a field or on a quick range.
    signal keyUsed()

    function takeFocus() {
        chips.itemAt(0).forceActiveFocus(Qt.TabFocusReason);
    }

    /// Clears the dates; `button`, which goes with them, hands its focus to a field.
    function _clear(button) {
        if (button.activeFocus)
            fromField.forceActiveFocus(Qt.OtherFocusReason);
        row.draftFrom = "";
        row.draftTo = "";
        _showDays();
    }

    /// Binds the fields to the draft again. Its days replace the typed text only when they change,
    /// so text that never reached the draft would stay.
    function _showDays() {
        fromField.text = Qt.binding(() => root.row.draftFrom);
        toField.text = Qt.binding(() => root.row.draftTo);
    }

    Connections {
        target: root.row
        function onDraftReset() { root._showDays(); }
    }

    /// A whole day, or none, goes into the draft; one after today becomes today.
    function _dayTyped(field, draftDay) {
        const day = field.text;
        if (day !== "" && !MediaLogic.isCivilDate(day))
            return;
        const late = day > row.today;
        row[draftDay] = late ? row.today : day;
        if (late)
            field.text = Qt.binding(() => root.row[draftDay]);
    }

    function submit() {
        row.submit();
        submitted();
    }

    spacing: 8

    PopoverTitle { visible: root.showTitle; text: qsTr("Posted"); Layout.leftMargin: 4 }
    Flow {
        Layout.fillWidth: true
        spacing: 6
        Repeater {
            id: chips
            model: MediaLogic.datePresets(root.row.today)
            delegate: Rectangle {
                id: chip
                required property var modelData
                required property int index
                readonly property bool on: root.row.draftFrom === modelData.from && root.row.draftTo === modelData.to

                function pick() {
                    root.row.draftFrom = modelData.from;
                    root.row.draftTo = modelData.to;
                    root._showDays();
                }

                objectName: "datePreset"
                width: chipText.implicitWidth + 20
                height: 28
                radius: 14
                color: on ? Theme.popupActive : (chipArea.containsMouse && root.hoverShown ? Theme.popupHover : Theme.buttonBg)
                border.width: 1
                border.color: on ? Theme.accent : "transparent"
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: modelData.label
                Accessible.focusable: true
                Accessible.checkable: true
                Accessible.checked: on
                Accessible.onPressAction: pick()
                Accessible.onToggleAction: pick()
                Keys.onPressed: event => {
                    root.keyUsed();
                    switch (event.key) {
                    case Qt.Key_Left:
                    case Qt.Key_Right: {
                        const next = chips.itemAt(index + (event.key === Qt.Key_Right ? 1 : -1));
                        if (next)
                            next.forceActiveFocus(Qt.TabFocusReason);
                        break;
                    }
                    case Qt.Key_Space:
                    case Qt.Key_Return:
                    case Qt.Key_Enter:
                        if (!event.isAutoRepeat)
                            pick();
                        break;
                    default: return;
                    }
                    event.accepted = true;
                }
                Text {
                    id: chipText
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    text: modelData.label
                    color: Theme.text
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                }
                MouseArea {
                    id: chipArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: chip.pick()
                }
                FocusRing { baseRadius: chip.radius; shown: chip.activeFocus }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text { text: qsTr("From"); color: Theme.textMuted; Layout.preferredWidth: 34
               font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
        PbTextField {
            id: fromField
            Layout.fillWidth: true
            implicitHeight: 32
            placeholderText: "YYYY-MM-DD"
            text: root.row.draftFrom
            error: text !== "" && !MediaLogic.isCivilDate(text)
            Accessible.name: qsTr("From day")
            onTextEdited: root._dayTyped(fromField, "draftFrom")
            onAccepted: root.submit()
            Keys.onPressed: root.keyUsed()
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text { text: qsTr("To"); color: Theme.textMuted; Layout.preferredWidth: 34
               font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
        PbTextField {
            id: toField
            Layout.fillWidth: true
            implicitHeight: 32
            placeholderText: "YYYY-MM-DD"
            text: root.row.draftTo
            error: text !== "" && !MediaLogic.isCivilDate(text)
            Accessible.name: qsTr("To day")
            onTextEdited: root._dayTyped(toField, "draftTo")
            onAccepted: root.submit()
            Keys.onPressed: root.keyUsed()
        }
    }
    Text {
        objectName: "postedSummary"
        textFormat: Text.PlainText
        Layout.fillWidth: true
        rightPadding: root.clearInSummary ? clearButton.width + 8 : 0
        text: root.row.datesInverted ? qsTr("From is after To.") : MediaLogic.postedSummary(root.row.draftFrom, root.row.draftTo).text
        color: root.row.datesInverted ? Theme.danger : Theme.textMuted
        wrapMode: root.clearInSummary ? Text.NoWrap : Text.Wrap
        elide: root.clearInSummary ? Text.ElideRight : Text.ElideNone
        font.pixelSize: 12
        font.family: Theme.fontFamily
        PbButton {
            id: clearButton
            objectName: "clearDates"
            visible: root.clearInSummary && root.row.dateCount > 0
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Clear dates")
            variant: "quiet"
            implicitHeight: 24
            leftPadding: 8
            rightPadding: 8
            font.pixelSize: 12
            hoverShown: root.hoverShown
            onClicked: root._clear(clearButton)
        }
    }
    RowLayout {
        visible: root.showSearch
        Layout.fillWidth: true
        PbButton {
            id: clearDatesButton
            visible: root.row.dateCount > 0
            text: qsTr("Clear dates")
            variant: "quiet"
            implicitHeight: 30
            onClicked: root._clear(clearDatesButton)
        }
        Item { Layout.fillWidth: true }
        PbButton {
            text: qsTr("Search")
            variant: "primary"
            implicitHeight: 30
            onClicked: root.submit()
        }
    }
}
