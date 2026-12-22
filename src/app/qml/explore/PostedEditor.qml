import QtQuick
import QtQuick.Layouts
import Panbooru

// The posted-date filter: quick ranges, From, To and a summary. It edits the draft dates of `row`
// (the SearchRow), and Enter in a field or the Search button submits it. Set `width`.
ColumnLayout {
    id: root

    required property Item row      // the SearchRow
    property bool showTitle: true
    property bool showSearch: true  // the Clear dates / Search button row
    /// Clear dates stands at the right of the summary, so that it takes no height of its own.
    property bool clearInSummary: false
    /// `row` was told to search, by Enter or the Search button.
    signal submitted()
    /// A key was pressed in a field.
    signal keyUsed()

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
            model: MediaLogic.datePresets(root.row.today)
            delegate: Rectangle {
                id: chip
                required property var modelData
                readonly property bool on: root.row.draftFrom === modelData.from && root.row.draftTo === modelData.to
                width: chipText.implicitWidth + 20
                height: 28
                radius: 14
                color: on ? Theme.popupActive : (chipArea.containsMouse ? Theme.popupHover : Theme.buttonBg)
                border.width: 1
                border.color: on ? Theme.accent : "transparent"
                Accessible.role: Accessible.Button
                Accessible.onPressAction: { root.row.draftFrom = modelData.from; root.row.draftTo = modelData.to; }
                Accessible.name: modelData.label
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
                    onClicked: { root.row.draftFrom = modelData.from; root.row.draftTo = modelData.to; }
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Text { text: qsTr("From"); color: Theme.textMuted; Layout.preferredWidth: 34
               font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
        PbTextField {
            Layout.fillWidth: true
            implicitHeight: 32
            placeholderText: "YYYY-MM-DD"
            text: root.row.draftFrom
            error: text !== "" && !MediaLogic.isCivilDate(text)
            Accessible.name: qsTr("From day")
            onTextEdited: if (MediaLogic.isCivilDate(text) || text === "") root.row.draftFrom = text > root.row.today ? root.row.today : text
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
            Layout.fillWidth: true
            implicitHeight: 32
            placeholderText: "YYYY-MM-DD"
            text: root.row.draftTo
            error: text !== "" && !MediaLogic.isCivilDate(text)
            Accessible.name: qsTr("To day")
            onTextEdited: if (MediaLogic.isCivilDate(text) || text === "") root.row.draftTo = text > root.row.today ? root.row.today : text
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
            onClicked: { root.row.draftFrom = ""; root.row.draftTo = ""; }
        }
    }
    RowLayout {
        visible: root.showSearch
        Layout.fillWidth: true
        PbButton {
            visible: root.row.dateCount > 0
            text: qsTr("Clear dates")
            variant: "quiet"
            implicitHeight: 30
            onClicked: { root.row.draftFrom = ""; root.row.draftTo = ""; }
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
