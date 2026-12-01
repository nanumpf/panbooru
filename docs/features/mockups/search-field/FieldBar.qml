import QtQuick
import QtQuick.Layouts
import Panbooru

// Variant of kit/SearchBar.qml for the search-field feature: the query is a list of tokens, each a
// list of colored segments, so single tags can carry a wavy underline, a selection or the caret.
//   tokens: [{ segs: [{s, c}], wavy?, selected?, caret? }]   (caret: draw the caret after it)
//   count: text right of the query ("18,302"), countColor, countBusy (faint pulse dots)
//   search: "idle" | "pending" | "soft" (pending, but the query is known to match nothing)
Item {
    id: root
    property var tokens: []
    property string placeholder: "Search tags…"
    property bool focused: true
    property string count: ""
    property color countColor: Theme.textFaint
    property bool countBusy: false
    property string search: "idle"
    property bool saved: false
    property color borderOverride: "transparent"
    property color wavyColor: Theme.danger
    property Component trailing: null
    readonly property alias field: shell
    readonly property alias tokenRow: row
    implicitHeight: 44
    height: 44

    function px(t) { return t }

    RowLayout {
        anchors.fill: parent
        spacing: 8
        IconButton { iconName: "saved"; label: "Save search"; iconColor: root.saved ? Theme.blue : Theme.textMuted; active: root.saved }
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
                    clip: true
                    Text {
                        visible: root.tokens.length === 0
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.placeholder; color: Theme.textFaint
                        font.pixelSize: 14; font.family: Theme.fontFamily
                    }
                    Row {
                        id: row
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 0
                        Repeater {
                            model: root.tokens
                            Row {
                                id: tok
                                required property var modelData
                                required property int index
                                Item {
                                    width: seg.width; height: 20
                                    Rectangle {
                                        visible: !!tok.modelData.selected
                                        x: -1; y: 0; width: parent.width + 2; height: 20; radius: 3
                                        color: "#664d6a96"
                                    }
                                    Row {
                                        id: seg
                                        anchors.verticalCenter: parent.verticalCenter
                                        Repeater {
                                            model: tok.modelData.segs
                                            Text {
                                                required property var modelData
                                                text: modelData.s
                                                color: modelData.c
                                                font.pixelSize: 14; font.family: Theme.fontFamily
                                                font.weight: modelData.w || Font.Normal
                                            }
                                        }
                                    }
                                    // Wavy underline (the tag that empties the result set).
                                    Canvas {
                                        visible: !!tok.modelData.wavy
                                        x: 0; y: 17; width: parent.width; height: 4
                                        onPaint: {
                                            const ctx = getContext("2d");
                                            ctx.reset();
                                            ctx.strokeStyle = root.wavyColor;
                                            ctx.lineWidth = 1.1;
                                            ctx.beginPath();
                                            for (let x = 0; x <= width; x += 1) {
                                                const y = 2 + Math.sin(x / 2.2) * 1.3;
                                                if (x === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
                                            }
                                            ctx.stroke();
                                        }
                                    }
                                }
                                Rectangle {
                                    visible: !!tok.modelData.caret
                                    width: 1.5; height: 18; color: Theme.text
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                                Text {
                                    visible: tok.index < root.tokens.length - 1 || !!tok.modelData.trailingSpace
                                    text: " "; font.pixelSize: 14; font.family: Theme.fontFamily
                                }
                            }
                        }
                    }
                }
                Loader { sourceComponent: root.trailing; Layout.alignment: Qt.AlignVCenter }
                Row {
                    visible: root.count !== "" || root.countBusy
                    Layout.alignment: Qt.AlignVCenter
                    Layout.rightMargin: 8
                    spacing: 3
                    Repeater {
                        model: root.countBusy ? 3 : 0
                        Rectangle { width: 3; height: 3; radius: 1.5; color: Theme.textFaint; opacity: 0.5 + index * 0.2
                                    anchors.verticalCenter: parent.verticalCenter }
                    }
                    Text {
                        visible: root.count !== ""
                        text: root.count; color: root.countColor
                        font.pixelSize: 12; font.family: Theme.fontFamily
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 18; Layout.rightMargin: 4; color: "#262c38"
                            visible: root.count !== "" || root.countBusy }
                IconButton { iconName: "rating"; label: "Rating"; iconSize: 17; implicitWidth: 30; implicitHeight: 30 }
                IconButton { iconName: "calendar"; label: "Posted"; iconSize: 17; implicitWidth: 30; implicitHeight: 30 }
                IconButton { iconName: "sort"; label: "Sort"; iconSize: 17; implicitWidth: 30; implicitHeight: 30 }
                IconButton { iconName: "image"; label: "Media type"; iconSize: 17; implicitWidth: 30; implicitHeight: 30 }
            }
        }
        Rectangle {
            readonly property color fill: root.search === "pending" ? "#7561c9" : root.search === "soft" ? "#2f2a45" : Theme.buttonBg
            Layout.preferredWidth: 78; Layout.preferredHeight: 38
            radius: Theme.radiusControl + 2; border.width: 1
            border.color: root.search === "pending" ? "#7561c9" : root.search === "soft" ? "#5a4f8a" : Theme.fieldBorder
            color: fill
            Text { anchors.centerIn: parent; text: "Search"
                   color: root.search === "pending" ? "#ffffff" : root.search === "soft" ? "#b9b0e0" : Theme.text
                   font.pixelSize: Theme.fontSize; font.weight: Font.Medium; font.family: Theme.fontFamily }
        }
        Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 22; color: Theme.separator }
        IconButton { iconName: "sliders"; label: "Gallery options" }
    }
}
