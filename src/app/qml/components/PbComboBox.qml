import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Select box with a themed drop-down list.
ComboBox {
    id: root

    implicitHeight: Math.max(Theme.controlHeight, Theme.touchTarget)
    implicitWidth: 180
    leftPadding: Shell.compact ? 16 : 12
    rightPadding: 34
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35
    font.pixelSize: Theme.fontSize
    font.family: Theme.fontFamily

    // Phone layout: a pill in the touch height, as PbButton.
    topInset: Shell.compact ? Math.max(0, (height - Theme.touchFill) / 2) : 0
    bottomInset: topInset

    background: Rectangle {
        radius: Shell.compact ? height / 2 : Theme.radiusControl
        color: root.down ? Theme.buttonPressed : root.hovered ? Theme.buttonHover : Theme.buttonBg
        FocusRing { baseRadius: parent.radius; shown: root.visualFocus }
    }

    contentItem: Text {
        textFormat: Text.PlainText
        text: root.displayText
        font: root.font
        color: Theme.text
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Icon {
        x: root.width - width - (Shell.compact ? 14 : 10)
        y: (root.height - height) / 2
        name: "right"
        size: 14
        color: Theme.textMuted
        rotation: 90
    }

    delegate: ItemDelegate {
        id: item
        required property var model
        required property int index
        width: ListView.view ? ListView.view.width : root.width
        height: Math.max(32, Theme.touchTarget)
        padding: 0
        leftPadding: 10
        rightPadding: 10
        hoverEnabled: true
        highlighted: root.highlightedIndex === index
        contentItem: Text {
            textFormat: Text.PlainText
            text: item.model[root.textRole] !== undefined ? item.model[root.textRole] : item.model.modelData
            font: root.font
            color: root.currentIndex === item.index ? Theme.blue : Theme.text
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            radius: Theme.radiusMenuItem
            color: item.highlighted || item.hovered ? Theme.popupHover : "transparent"
        }
    }

    popup: Popup {
        id: list
        // Android Back closes it (Escape already does).
        onOpened: Layers.push(list, () => list.close())
        onClosed: Layers.remove(list)
        Component.onDestruction: Layers.remove(list)
        y: root.height + 4
        width: root.width
        padding: 6
        implicitHeight: Math.min(contentItem.implicitHeight + 12, 320)
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        enter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.popoverMs }
        }
        contentItem: ListView {
            id: comboList
            WheelScroller { flickable: comboList }
            clip: true
            implicitHeight: contentHeight
            model: root.popup.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator {}
        }
        background: PopupSurface {}
    }

    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
