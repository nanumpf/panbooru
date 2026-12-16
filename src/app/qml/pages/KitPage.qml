import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Dev-only component gallery. Start the app with PANBOORU_KIT=1. Other values open one demo
// automatically (popover, menu, dialog, confirm, prompt, toast) or scroll (scroll).
// PANBOORU_KIT=tasks opens the background-task gallery (TasksKitPage) instead.
Item {
    id: page

    readonly property string demo: typeof panbooruKit === "string" ? panbooruKit : ""
    readonly property var iconNames: ["search", "book-image", "heart", "plus", "x", "sort", "up", "shuffle",
        "star", "rating", "calendar", "image", "film", "play", "animate", "settings", "sliders", "external",
        "download", "full", "panel", "left", "right", "pin", "saved", "artist", "character", "pencil",
        "check", "trash", "target"]
    readonly property string sampleSvg: "data:image/svg+xml;utf8,"
        + "<svg xmlns='http://www.w3.org/2000/svg' width='320' height='200'>"
        + "<defs><linearGradient id='g' x1='0' y1='0' x2='1' y2='1'><stop offset='0' stop-color='%23e0707f'/>"
        + "<stop offset='0.5' stop-color='%23c7a4d8'/><stop offset='1' stop-color='%234d8fd1'/></linearGradient></defs>"
        + "<rect width='320' height='200' fill='url(%23g)'/><circle cx='230' cy='60' r='34' fill='%23ffffffaa'/>"
        + "<path d='M0 200 L110 90 L190 160 L240 120 L320 200 Z' fill='%2312182299'/></svg>"

    Component.onCompleted: autoDemo.start()
    Timer {
        id: autoDemo
        interval: 400
        onTriggered: {
            switch (page.demo) {
            case "popover": pop.toggle(popBtn); break;
            case "menu": menu.show(menuArea, 90, 40, page.menuItems); break;
            case "dialog": dialog.open(); break;
            case "confirm": confirm.open(); break;
            case "prompt": prompt.ask("Rename album", ""); prompt.showError = true; break;
            case "toast": toastBtn.clicked(); break;
            case "scroll": flick.contentY = flick.contentHeight - flick.height; break;
            }
        }
    }

    readonly property var menuItems: [
        { id: "open", label: "Open", icon: "external", shortcut: "Enter" },
        { id: "add", label: "Add to album", icon: "book-image" },
        { id: "fav", label: "Favorite", icon: "heart", shortcut: "F" },
        { id: "dl", label: "Download", icon: "download", disabled: true },
        { id: "rm", label: "Remove from album", icon: "trash", danger: true, separator: true, shortcut: "Mod+Backspace" }
    ]

    Rectangle { anchors.fill: parent; color: Theme.background }

    Flickable {
        id: flick
        WheelScroller { flickable: flick }
        anchors.fill: parent
        contentWidth: width
        contentHeight: content.implicitHeight + 64
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: content
            x: 32
            y: 28
            width: flick.width - 64
            spacing: 26

            component Section: ColumnLayout {
                id: sec
                property string heading
                default property alias body: inner.data
                Layout.fillWidth: true
                spacing: 12
                Text {
                    textFormat: Text.PlainText
                    text: sec.heading
                    color: Theme.textMuted
                    font.pixelSize: 11
                    font.capitalization: Font.AllUppercase
                    font.letterSpacing: 0.8
                }
                Flow {
                    id: inner
                    Layout.fillWidth: true
                    spacing: 12
                }
            }

            Text { text: "Panbooru UI kit"; color: Theme.text; font.pixelSize: 25; font.weight: Font.Medium }

            Section {
                heading: "Icons (Lucide)"
                Repeater {
                    model: page.iconNames
                    delegate: Column {
                        required property string modelData
                        spacing: 4
                        width: 62
                        Icon { name: modelData; anchors.horizontalCenter: parent.horizontalCenter }
                        Text { text: modelData; color: Theme.textFaint; font.pixelSize: 9; width: parent.width
                            textFormat: Text.PlainText
                            horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight }
                    }
                }
                Icon { name: "heart"; size: 32; color: Theme.red }
                Icon { name: "check"; size: 32; color: Theme.green }
                Icon { name: "star"; size: 32; color: Theme.yellow }
            }

            Section {
                heading: "Buttons"
                PbButton { text: "Plain" }
                PbButton { text: "Primary"; variant: "primary" }
                PbButton { text: "Delete album"; variant: "danger" }
                PbButton { text: "Quiet"; variant: "quiet" }
                PbButton { text: "With icon"; iconName: "download" }
                PbButton { text: "Disabled"; enabled: false }
                PbButton { text: "Primary disabled"; variant: "primary"; enabled: false }
            }

            Section {
                heading: "Icon buttons (hover for tooltip)"
                IconButton { iconName: "book-image"; label: "Add to album"; shortcut: "A" }
                IconButton { iconName: "heart"; label: "Favorite"; shortcut: "F"; tone: "accent" }
                IconButton { iconName: "download"; label: "Download"; shortcut: "D" }
                IconButton { iconName: "external"; label: "Open booru page" }
                IconButton { iconName: "full"; label: "Fullscreen"; shortcut: "F" }
                IconButton { iconName: "panel"; label: "Details"; checkable: true; checked: true; shortcut: "I" }
                IconButton { iconName: "trash"; label: "Remove"; tone: "danger"; shortcut: "Mod+Backspace" }
                IconButton { iconName: "settings"; label: "Settings"; enabled: false }
            }

            Section {
                heading: "Fields and toggles"
                PbTextField { width: 240; placeholderText: "Text field" }
                PbTextField { width: 240; text: "Focused"; Component.onCompleted: forceActiveFocus() }
                PbTextField { width: 240; text: "With error"; error: true }
                PbTextField { width: 240; placeholderText: "Search"; leadingIcon: "search" }
                PbCheckBox { text: "Checked"; checked: true }
                PbCheckBox { text: "Unchecked" }
                PbCheckBox { text: "Indeterminate"; tristate: true; checkState: Qt.PartiallyChecked }
                PbSwitch { text: "Switch"; checked: true }
                PbSwitch { text: "Off" }
                PbComboBox { model: ["Newest", "Oldest", "Random", "Score"] }
                Row {
                    spacing: 10
                    PbSlider { id: slider; from: 80; to: 320; value: 190 }
                    Text { text: Math.round(slider.value) + " px"; color: Theme.textMuted
                        textFormat: Text.PlainText
                        anchors.verticalCenter: parent.verticalCenter }
                }
            }

            Section {
                heading: "Popover, context menu, toasts, dialogs"
                PbButton { id: popBtn; text: "Popover"; onClicked: pop.toggle(popBtn) }
                Rectangle {
                    id: menuArea
                    width: 190; height: 34; radius: Theme.radiusControl
                    color: "transparent"; border.width: 1; border.color: Theme.fieldBorder
                    Text { anchors.centerIn: parent; text: "Right-click here"; color: Theme.textMuted }
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton | Qt.LeftButton
                        onClicked: m => menu.show(menuArea, m.x, m.y, page.menuItems)
                    }
                }
                PbButton { id: toastBtn; text: "Toast + action"
                    onClicked: Toasts.show("Opened in background", { action: { label: "Open", run: function () {
                        Toasts.show("Opened", { tone: "info", duration: 2500 }); } } }) }
                PbButton { text: "Info toast"; onClicked: Toasts.show("Saved search renamed", { tone: "info" }) }
                PbButton { text: "Anchored toast"
                    onClicked: Toasts.show("Opened in background", { anchorItem: anchorTag, id: "anchored",
                        action: { label: "Open", run: function () {} } }) }
                Rectangle { id: anchorTag; width: 90; height: 28; radius: 14; color: Theme.popupHover
                    Text { anchors.centerIn: parent; text: "tag_name"; color: Theme.blue } }
                PbButton { text: "Dialog"; onClicked: dialog.open() }
                PbButton { text: "Confirm"; onClicked: confirm.open() }
                PbButton { text: "Prompt"; onClicked: prompt.ask("Rename album", "My album") }
            }

            Section {
                heading: "Progress and empty state"
                Spinner {}
                Spinner { size: 32; color: Theme.blue }
                PbProgressBar { width: 220; value: 0.62; anchors.verticalCenter: undefined }
                PbProgressBar { width: 220; indeterminate: true }
                EmptyState {
                    width: 360; height: 170
                    iconName: "heart"
                    title: "No favorites yet"
                    description: "Heart an image to keep it here."
                    PbButton { text: "Browse"; variant: "primary" }
                }
            }

            Section {
                heading: "Squircle thumbnails (radius 23, inset favorite outline)"
                Repeater {
                    model: [ { w: 240, h: 160, o: false }, { w: 240, h: 160, o: true },
                             { w: 130, h: 190, o: true }, { w: 300, h: 110, o: false }, { w: 60, h: 60, o: true } ]
                    delegate: SquircleImage {
                        required property var modelData
                        width: modelData.w; height: modelData.h
                        source: page.sampleSvg
                        outlined: modelData.o
                    }
                }
                SquircleImage { width: 160; height: 120 }
                SquircleMask {
                    width: 160; height: 120; outlined: true
                    Rectangle { anchors.fill: parent; gradient: Gradient {
                        GradientStop { position: 0; color: "#2d5f8a" }
                        GradientStop { position: 1; color: "#7b3f6e" } } }
                    Text { anchors.centerIn: parent; text: "mask"; color: "white" }
                }
            }
        }
    }

    Popover {
        id: pop
        ColumnLayout {
            spacing: 2
            Text { text: "Rating"; color: Theme.textMuted; font.pixelSize: 11; leftPadding: 8; topPadding: 4; bottomPadding: 4 }
            PbCheckBox { text: "General"; checked: true }
            PbCheckBox { text: "Sensitive" }
            PbCheckBox { text: "Questionable"; tristate: true; checkState: Qt.PartiallyChecked }
            PbSlider { Layout.fillWidth: true; value: 0.4 }
        }
    }

    ContextMenu { id: menu }

    PbDialog {
        id: dialog
        title: "Dialog frame"
        confirmText: "Save"
        Text { width: parent.width; wrapMode: Text.Wrap; color: "#929daf"
            text: "Closes on Escape or Cancel; outside clicks are ignored." }
    }
    ConfirmDialog {
        id: confirm
        title: "Delete this album?"
        confirmText: "Delete album"
        danger: true
    }
    TextPromptDialog { id: prompt; placeholder: "Album name" }
}
