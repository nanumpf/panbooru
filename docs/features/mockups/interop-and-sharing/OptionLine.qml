import QtQuick
import QtQuick.Layouts
import Panbooru

// Checkbox + faint hint on one line.
RowLayout {
    property string text
    property string hint
    property bool checked: true
    property real boxWidth: 0
    spacing: 2
    PbCheckBox { text: parent.text; checked: parent.checked; Layout.preferredWidth: parent.boxWidth > 0 ? parent.boxWidth : implicitWidth }
    Text { visible: parent.hint !== ""; text: parent.hint; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
}
