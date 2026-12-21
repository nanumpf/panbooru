import QtQuick
import QtQuick.Layouts
import Panbooru

// Phone layout: the search row's filters in a bottom sheet. Each row opens the same popover the
// desktop button opens, so both edit the one draft in SearchRow; Search applies it as today.
BottomSheet {
    id: root

    required property Item row   // the SearchRow

    title: qsTr("Filters")

    ColumnLayout {
        width: parent.width
        spacing: 0

        Text {
            textFormat: Text.PlainText
            visible: root.row.resultTotalLabel !== ""
            Layout.fillWidth: true
            Layout.bottomMargin: 8
            text: root.row.resultTotalLabel
            color: Theme.textMuted
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }

        FilterRow {
            visible: root.row.showBooruChoice || root.row.showBooruChip
            icon: "layers"
            label: qsTr("Booru")
            value: root.row.multi ? qsTr("Multi-Booru") : root.row.booruEntry.name || ""
            onActivated: root.row.openFilter("booru", this)
        }
        FilterRow {
            visible: root.row.showRating
            icon: "rating"
            label: qsTr("Rating")
            value: root.row.draftRating.length === root.row.ratingChoices.length ? qsTr("All")
                   : root.row.draftRating.join(", ")
            onActivated: root.row.openFilter("rating", this)
        }
        FilterRow {
            visible: root.row.showDates
            icon: "calendar"
            label: qsTr("Posted")
            value: root.row.dateCount ? MediaLogic.postedSummary(root.row.draftFrom, root.row.draftTo).text
                                      : qsTr("Any time")
            onActivated: root.row.openFilter("date", this)
        }
        FilterRow {
            icon: root.row.orderIcon(root.row.draftSort)
            label: qsTr("Sort")
            value: root.row.draftSort
            onActivated: root.row.openFilter("sort", this)
        }
        FilterRow {
            visible: root.row.showMedia
            icon: root.row.mediaIcon()
            label: qsTr("Media type")
            value: root.row.draftMedia.length === root.row.mediaChoices.length ? qsTr("All")
                   : root.row.draftMedia.join(", ")
            onActivated: root.row.openFilter("media", this)
        }
        FilterRow {
            icon: "sliders"
            label: qsTr("Gallery options")
            onActivated: root.row.openFilter("options", this)
        }
        FilterRow {
            visible: root.row.blacklistState !== ""
            icon: "eye"
            label: root.row.blacklistLabel
            value: qsTr("Tap to turn %1").arg(root.row.blacklistState === "off" ? qsTr("on") : qsTr("off"))
            onActivated: root.row.blacklistToggleRequested()
        }
        // What the desktop shows in the blacklist tooltip.
        Text {
            visible: root.row.blacklistState !== "" && root.row.blacklistTooltip !== ""
            Layout.fillWidth: true
            Layout.leftMargin: 44
            Layout.bottomMargin: 8
            text: root.row.blacklistTooltip
            textFormat: Text.StyledText
            wrapMode: Text.Wrap
            color: Theme.textMuted
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }

        PbButton {
            Layout.fillWidth: true
            Layout.topMargin: 12
            implicitHeight: Math.max(36, Theme.touchTarget)
            text: qsTr("Search")
            variant: "primary"
            onClicked: {
                root.close();
                root.row.submit();
            }
        }
    }

    component FilterRow: Rectangle {
        id: filterRow
        property string icon
        property string label
        property string value
        signal activated()

        Layout.fillWidth: true
        implicitHeight: Math.max(48, Theme.touchTarget)
        radius: Theme.radiusMenuItem
        color: tap.pressed ? Theme.popupHover : "transparent"
        Accessible.role: Accessible.Button
        Accessible.name: label
        Accessible.description: value
        Accessible.onPressAction: activated()

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 14
            Icon { name: filterRow.icon; size: 20; color: Theme.text }
            Text {
                textFormat: Text.PlainText
                text: filterRow.label
                color: Theme.text
                font.pixelSize: Theme.fontSize + 1
                font.family: Theme.fontFamily
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                text: filterRow.value
                elide: Text.ElideRight
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
            Icon { name: "chevron-right"; size: 16; color: Theme.textMuted }
        }
        MouseArea {
            id: tap
            anchors.fill: parent
            onClicked: filterRow.activated()
        }
    }
}
