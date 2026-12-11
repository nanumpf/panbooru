import QtQuick
import QtQuick.Layouts
import Panbooru

// "Search help" panel of the search row (docs/features/search-field.md, "Search help"): example
// queries grouped as Tags and Filters, each with its meaning, then a closing note. `local` picks
// the place's list (Favorites and albums, or Explore; core/searchhelp.cpp). A row is a button:
// click, Enter or Space emits `picked(example)` and closes the panel; F1 closes it too. On a
// narrow window it opens as a bottom sheet (Popover).
Popover {
    id: root

    property bool local: false
    readonly property var entries: QuerySyntax.helpEntries(local)

    signal picked(string example)

    function pick(example) {
        root.closeExplicit();
        root.picked(example);
    }

    onOpened: Layers.push(root, function () { root.closeExplicit(); })
    onClosed: Layers.remove(root)

    ColumnLayout {
        id: content
        width: 420
        spacing: 2
        focus: true

        Keys.onPressed: event => {
            if (event.key !== Qt.Key_F1)
                return;
            event.accepted = true;
            const target = root.opener || root.anchor;
            root.closeExplicit();
            if (target && target.visible)
                target.forceActiveFocus(Qt.PopupFocusReason);
        }

        Text {
            Layout.leftMargin: 4
            text: qsTr("Search help")
            color: Theme.text
            font.pixelSize: Theme.fontSize
            font.weight: Font.DemiBold
            font.family: Theme.fontFamily
        }

        Repeater {
            model: root.entries
            delegate: ColumnLayout {
                id: entry
                required property var modelData
                required property int index
                readonly property bool startsGroup: index === 0
                                                    || root.entries[index - 1].group !== modelData.group
                Layout.fillWidth: true
                spacing: 2

                Text {
                    visible: entry.startsGroup
                    Layout.leftMargin: 4
                    Layout.topMargin: 6
                    text: entry.modelData.group
                    color: Theme.textMuted
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    font.family: Theme.fontFamily
                }

                Rectangle {
                    id: row
                    Layout.fillWidth: true
                    implicitHeight: Math.max(28, Math.max(exampleText.implicitHeight,
                                                          meaningText.implicitHeight) + 10)
                    radius: Theme.radiusMenuItem
                    color: rowArea.containsMouse || row.activeFocus ? Theme.popupHover : "transparent"
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: entry.modelData.example + " " + entry.modelData.meaning
                    Accessible.onPressAction: root.pick(entry.modelData.example)
                    Keys.onReturnPressed: root.pick(entry.modelData.example)
                    Keys.onEnterPressed: root.pick(entry.modelData.example)
                    Keys.onSpacePressed: root.pick(entry.modelData.example)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 12
                        // In the search field's font, as it will read there.
                        Text {
                            id: exampleText
                            Layout.preferredWidth: 176
                            Layout.alignment: Qt.AlignVCenter
                            text: entry.modelData.example
                            elide: Text.ElideRight
                            color: Theme.text
                            font.pixelSize: 14
                            font.family: Theme.fontFamily
                        }
                        Text {
                            id: meaningText
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignVCenter
                            text: entry.modelData.meaning
                            wrapMode: Text.Wrap
                            color: Theme.textMuted
                            font.pixelSize: Theme.fontSize
                            font.family: Theme.fontFamily
                        }
                    }
                    MouseArea {
                        id: rowArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.pick(entry.modelData.example)
                    }
                    FocusRing { baseRadius: Theme.radiusMenuItem; shown: row.activeFocus }
                }
            }
        }

        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            Layout.topMargin: 6
            text: QuerySyntax.helpNote(root.local)
            wrapMode: Text.Wrap
            color: Theme.textMuted
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }
    }
}
