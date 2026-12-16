import QtQuick
import Panbooru

// Simplified key visualization for tooltips and menus: "Mod+Shift+Z" becomes three small caps.
// Tokens: Mod (Cmd on macOS, Ctrl elsewhere), Shift, Alt, Ctrl, Backspace, Enter, Esc, Space, or a key.
Row {
    id: root
    property string shortcut
    property color color: Theme.textMuted

    readonly property bool mac: Qt.platform.os === "osx"
    readonly property var parts: {
        if (!shortcut)
            return [];
        return shortcut.split("+").map(function (p) {
            switch (p) {
            case "Mod": return mac ? "⌘" : "Ctrl";
            case "Shift": return mac ? "⇧" : "Shift";
            case "Alt": return mac ? "⌥" : "Alt";
            case "Ctrl": return mac ? "⌃" : "Ctrl";
            case "Backspace": return mac ? "⌫" : "Backspace";
            case "Enter": return mac ? "↩" : "Enter";
            case "Esc": return "Esc";
            case "Space": return "Space";
            default: return p;
            }
        });
    }

    spacing: 3
    visible: parts.length > 0

    Repeater {
        model: root.parts
        delegate: Rectangle {
            required property string modelData
            implicitWidth: Math.max(18, cap.implicitWidth + 10)
            implicitHeight: 18
            radius: 5
            color: "#1affffff"
            border.width: 1
            border.color: "#14ffffff"
            Text {
                id: cap
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: parent.modelData
                color: root.color
                font.pixelSize: 11
                font.family: Theme.fontFamily
            }
        }
    }
}
