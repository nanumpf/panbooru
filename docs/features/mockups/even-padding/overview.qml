import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Even padding: today (left) next to the proposal (right), drawn at 2x. Shaded strips are the
// insets that should match: red where left and top/bottom differ today, green where they match.
// The rule: a leading icon, cover or checkbox is centred in a square as tall as its container,
// so its left inset equals its top and bottom insets. Popups pad 6 on every side.
Rectangle {
    id: page
    width: 1680
    height: col.implicitHeight + 60
    color: Theme.background

    readonly property real s: 2

    // ---- shared pieces ----------------------------------------------------------------------

    component G: Rectangle {
        property bool ok: false
        color: ok ? Theme.green : Theme.red
        opacity: 0.5
    }

    component Zoom: Item {
        default property alias content: inner.data
        property real factor: page.s
        width: inner.childrenRect.width * factor + 24
        height: inner.childrenRect.height * factor + 24
        Item {
            id: inner
            x: 12; y: 12
            scale: parent.factor
            transformOrigin: Item.TopLeft
        }
    }

    component Cover: SquircleMask {
        id: cv
        property real hue: 0.6
        property int seed: 1
        radius: 6
        Art { anchors.fill: parent; hue: cv.hue; seed: cv.seed }
    }

    component Caption: Column {
        property string title
        property string before
        property string after
        width: 300
        spacing: 6
        Text { width: parent.width; text: parent.title; color: Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold; font.family: Theme.fontFamily; wrapMode: Text.Wrap }
        Text { width: parent.width; text: parent.before; color: Theme.red; font.pixelSize: 12; font.family: Theme.fontFamily; wrapMode: Text.Wrap; lineHeight: 1.3 }
        Text { width: parent.width; text: parent.after; color: Theme.green; font.pixelSize: 12; font.family: Theme.fontFamily; wrapMode: Text.Wrap; lineHeight: 1.3 }
    }

    // ---- context menu (gallery tile) ------------------------------------------------------------

    component MenuMock: PopupSurface {
        id: m
        property bool after: false
        readonly property int padX: 6
        readonly property int padY: after ? 6 : 9
        readonly property int iconX: after ? 8 : 10
        readonly property var items: [
            { label: "Add to album", icon: "book-image" },
            { label: "Favorite", icon: "heart" },
            { label: "Download", icon: "download" },
            { label: "Open booru page", icon: "external" }
        ]
        width: 190 + 2 * padX
        height: items.length * 32 + 2 * padY
        Repeater {
            model: m.items
            Rectangle {
                required property var modelData
                required property int index
                x: m.padX; y: m.padY + index * 32
                width: 190; height: 32
                radius: Theme.radiusMenuItem
                color: index === 0 ? Theme.popupHover : "transparent"
                Icon { x: m.iconX; y: 8; name: modelData.icon; size: 16 }
                Text { x: 36; anchors.verticalCenter: parent.verticalCenter; text: modelData.label; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
            }
        }
        // popup padding
        G { ok: m.after; x: 0; y: m.padY; width: m.padX; height: 32 }
        G { ok: m.after; x: m.padX; y: 0; width: 190; height: m.padY }
        // item insets around the first icon
        G { ok: m.after; x: m.padX; y: m.padY + 8; width: m.iconX; height: 16 }
        G { ok: m.after; x: m.padX + m.iconX; y: m.padY; width: 16; height: 8 }
        G { ok: m.after; x: m.padX + m.iconX; y: m.padY + 24; width: 16; height: 8 }
    }

    // ---- album picker -----------------------------------------------------------------------------

    component PickerMock: PopupSurface {
        id: p
        property bool after: false
        readonly property int padX: after ? 6 : 8
        readonly property int padY: after ? 6 : 9
        readonly property int rowH: after ? 32 : 33
        readonly property int boxX: after ? 7 : 4
        readonly property int coverSize: after ? 24 : 25
        readonly property int coverX: boxX + 18 + (after ? 8 : 10)
        readonly property int textX: after ? 67 : 67
        readonly property var albums: [
            { n: "Wallpapers", hue: 0.58, seed: 3, state: 2, target: true },
            { n: "Sketches", hue: 0.08, seed: 5, state: 1 },
            { n: "Landscapes", hue: 0.33, seed: 9, state: 0 }
        ]
        readonly property int w: 268
        readonly property int titleH: 22
        readonly property int buttonH: after ? 32 : 34
        width: w + 2 * padX
        height: padY + titleH + albums.length * (rowH + 4) + 1 + 4 + buttonH + padY

        Text {
            x: p.padX + (p.after ? 8 : 6); y: p.padY + 2
            text: "Albums"; color: Theme.textMuted
            font.pixelSize: 12; font.weight: Font.DemiBold; font.family: Theme.fontFamily
        }
        Repeater {
            model: p.albums
            Item {
                id: r
                required property var modelData
                required property int index
                x: p.padX; y: p.padY + p.titleH + index * (p.rowH + 4)
                width: p.w; height: p.rowH
                Rectangle {
                    visible: p.after && r.index === 1
                    width: p.w - 30; height: p.rowH
                    radius: Theme.radiusMenuItem
                    color: Theme.popupHover
                }
                Rectangle {
                    x: p.boxX; y: (p.rowH - 18) / 2; width: 18; height: 18; radius: 5
                    color: r.modelData.state === 0 ? Theme.fieldBg : Theme.accent
                    border.width: 1; border.color: r.modelData.state === 0 ? "#46506a" : Theme.accent
                    Icon { anchors.centerIn: parent; visible: r.modelData.state === 2; name: "check"; size: 14; color: Theme.primaryText }
                    Rectangle { anchors.centerIn: parent; visible: r.modelData.state === 1; width: 8; height: 2; radius: 1; color: Theme.primaryText }
                }
                Cover { x: p.coverX; y: (p.rowH - p.coverSize) / 2; width: p.coverSize; height: p.coverSize; hue: r.modelData.hue; seed: r.modelData.seed }
                Text { x: p.textX; anchors.verticalCenter: parent.verticalCenter; text: r.modelData.n; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                Rectangle {
                    x: p.w - 28 - (p.after ? 2 : 0); y: (p.rowH - 28) / 2; width: 28; height: 28
                    radius: Theme.radiusControl
                    color: r.modelData.target ? Theme.popupActive : "transparent"
                    Icon { anchors.centerIn: parent; name: "target"; size: 16; color: r.modelData.target ? Theme.green : Theme.textMuted }
                }
            }
        }
        Rectangle {
            x: p.padX; y: p.padY + p.titleH + p.albums.length * (p.rowH + 4)
            width: p.w; height: 1; color: Theme.separator
        }
        Rectangle {
            id: create
            x: p.padX; y: p.padY + p.titleH + p.albums.length * (p.rowH + 4) + 5
            width: p.w; height: p.buttonH
            radius: p.after ? Theme.radiusMenuItem : Theme.radiusControl
            color: Theme.popupHover
            readonly property int iconX: p.after ? 8 : 16
            Icon { x: create.iconX; y: (create.height - 16) / 2; name: "plus"; size: 16 }
            Text { x: p.after ? 36 : 40; anchors.verticalCenter: parent.verticalCenter; text: "Create album"; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
            G { ok: p.after; x: 0; y: (create.height - 16) / 2; width: create.iconX; height: 16 }
            G { ok: p.after; x: create.iconX; y: 0; width: 16; height: (create.height - 16) / 2 }
            G { ok: p.after; x: create.iconX; y: create.height - (create.height - 16) / 2; width: 16; height: (create.height - 16) / 2 }
        }
        // popup padding
        G { ok: p.after; x: 0; y: p.padY + p.titleH; width: p.padX; height: p.rowH }
        G { ok: p.after; x: p.padX; y: 0; width: 120; height: p.padY }
        // checkbox insets in the second row
        G { ok: p.after; x: p.padX; y: p.padY + p.titleH + p.rowH + 4 + (p.rowH - 18) / 2; width: p.boxX; height: 18 }
        G { ok: p.after; x: p.padX + p.boxX; y: p.padY + p.titleH + p.rowH + 4; width: 18; height: (p.rowH - 18) / 2 }
        G { ok: p.after; x: p.padX + p.boxX; y: p.padY + p.titleH + 2 * p.rowH + 4 - (p.rowH - 18) / 2; width: 18; height: (p.rowH - 18) / 2 }
        // target button to the row's right edge vs top
        G { ok: p.after; visible: p.after; x: p.padX + p.w - 2; y: p.padY + p.titleH + 2; width: 2; height: 28 }
        G { ok: p.after; x: p.padX + p.w - 28 - (p.after ? 2 : 0); y: p.padY + p.titleH; width: 28; height: (p.rowH - 28) / 2 }
    }

    // ---- toast ------------------------------------------------------------------------------------

    component ToastMock: PopupSurface {
        id: t
        property bool after: false
        readonly property int padL: after ? 10 : 12
        readonly property int padR: after ? 5 : 6
        radius: 18
        color: Theme.toastSuccessBg
        border.color: Theme.toastSuccessBorder
        shadowStrength: 0.5
        height: 36
        width: padL + 16 + 8 + msg.implicitWidth + 8 + action.width + padR
        Icon { id: ic; x: t.padL; y: 10; name: "check"; size: 16; color: Theme.toastSuccessAccent }
        Text { id: msg; x: t.padL + 24; anchors.verticalCenter: parent.verticalCenter; text: "Added to Wallpapers"; color: "#e8ecf4"; font.pixelSize: 13; font.family: Theme.fontFamily }
        Rectangle {
            id: action
            x: t.width - width - t.padR; y: 5
            width: undo.implicitWidth + 22; height: 26; radius: 13
            color: Qt.alpha(Theme.toastSuccessAccent, 0.16)
            Text { id: undo; anchors.centerIn: parent; text: "Undo"; color: Theme.toastSuccessAccent; font.pixelSize: 13; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        }
        G { ok: t.after; x: 0; y: 10; width: t.padL; height: 16 }
        G { ok: t.after; x: t.padL; y: 0; width: 16; height: 10 }
        G { ok: t.after; x: t.width - t.padR; y: 5; width: t.padR; height: 26 }
        G { ok: t.after; x: action.x; y: 0; width: action.width; height: 5 }
    }

    // ---- text button with icon -----------------------------------------------------------------

    component ButtonMock: Item {
        id: b
        property bool after: false
        width: btn.width; height: btn.height
        PbButton { id: btn; iconName: "plus"; text: "New workspace"; leftPadding: b.after ? 9 : 16 }
        G { ok: b.after; x: 0; y: 9; width: btn.leftPadding; height: 16 }
        G { ok: b.after; x: btn.leftPadding; y: 0; width: 16; height: 9 }
    }

    // ---- text field with a leading icon (album picker search, 30 px) -----------------------------

    component FieldMock: Item {
        id: f
        property bool after: false
        readonly property int iconX: after ? 7 : 11
        width: 240; height: 30
        PbTextField {
            width: 240; implicitHeight: 30
            leadingIcon: f.after ? "" : "search"
            leftPadding: f.after ? 7 + 16 + 8 : 34
            placeholderText: "Search albums"
        }
        Icon { visible: f.after; x: 7; y: 7; name: "search"; size: 16; color: Theme.textMuted }
        G { ok: f.after; x: 0; y: 7; width: f.iconX; height: 16 }
        G { ok: f.after; x: f.iconX; y: 0; width: 16; height: 7 }
    }

    // ---- blacklist pill in the search field ------------------------------------------------------

    component PillMock: Rectangle {
        id: pl
        property bool after: false
        readonly property int padL: after ? 6 : 9
        width: padL + 14 + 6 + lbl.implicitWidth + 9
        height: 26; radius: 7
        color: Theme.buttonHover
        Icon { x: pl.padL; y: 6; name: "eye"; size: 14; color: Theme.textMuted }
        Text { id: lbl; x: pl.padL + 20; anchors.verticalCenter: parent.verticalCenter; text: "Blacklist on"; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily }
        G { ok: pl.after; x: 0; y: 6; width: pl.padL; height: 14 }
        G { ok: pl.after; x: pl.padL; y: 0; width: 14; height: 6 }
    }

    // ---- workspace chip in the sidebar header ------------------------------------------------------

    component ChipMock: Rectangle {
        id: c
        property bool after: false
        readonly property int padL: after ? 7 : 9
        readonly property int shield: after ? 14 : 13
        width: padL + shield + 6 + nm.implicitWidth + 6 + 14 + 7
        height: 28; radius: 8
        color: "#1b1d24"
        Icon { x: c.padL; y: (28 - c.shield) / 2; name: "rating"; size: c.shield; color: Theme.green }
        Text { id: nm; x: c.padL + c.shield + 6; anchors.verticalCenter: parent.verticalCenter; text: "Default"; color: Theme.textMuted; font.pixelSize: 12 }
        Icon { x: c.width - 7 - 14; y: 7; name: "log-out"; size: 14; color: Theme.textMuted }
        G { ok: c.after; x: 0; y: (28 - c.shield) / 2; width: c.padL; height: c.shield }
        G { ok: c.after; x: c.padL; y: 0; width: c.shield; height: (28 - c.shield) / 2 }
        G { ok: true; x: c.width - 7; y: 7; width: 7; height: 14 }
        G { ok: true; x: c.width - 21; y: 0; width: 14; height: 7 }
    }

    // ---- workspace picker row --------------------------------------------------------------------

    component WorkspaceRowMock: Rectangle {
        id: w
        property bool after: false
        readonly property int padL: after ? 13 : 14
        readonly property int padR: after ? 13 : 10
        width: 468; height: 56; radius: 10
        color: "#08ffffff"
        Column {
            id: txt
            x: w.padL; anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text { text: "Default"; color: Theme.text; font.pixelSize: 14 }
            Text { text: "Last used 3 min ago"; color: Theme.textMuted; font.pixelSize: 11 }
        }
        Row {
            id: btns
            x: w.width - w.padR - width; y: 13
            spacing: 6
            PbButton { text: "Open"; variant: "primary"; implicitHeight: 30 }
            PbButton { text: "Rename"; variant: "quiet"; implicitHeight: 30 }
            PbButton { text: "Delete"; variant: "quiet"; implicitHeight: 30 }
        }
        G { ok: w.after; x: w.width - w.padR; y: 13; width: w.padR; height: 30 }
        G { ok: w.after; x: btns.x; y: 0; width: 60; height: 13 }
        G { ok: w.after; x: 0; y: txt.y; width: w.padL; height: txt.height }
        G { ok: w.after; x: w.padL; y: 0; width: 60; height: txt.y }
    }

    // ---- page --------------------------------------------------------------------------------------

    Column {
        id: col
        x: 40; y: 30
        spacing: 34

        Row {
            spacing: 40
            Item { width: 300; height: 1 }
            Text { width: 600; text: "Today"; color: Theme.textMuted; font.pixelSize: 13; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
            Text { text: "Proposal"; color: Theme.textMuted; font.pixelSize: 13; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        }

        Row {
            spacing: 40
            Caption {
                title: "Context menu"
                before: "Item: icon 10 left, 8 top and bottom.\nPopup: 6 left, 9 top and bottom (Popover pins top/bottom to 9; ContextMenu's padding: 6 only reaches the sides)."
                after: "Item: icon 8 on every side (32 px row, 16 px icon).\nPopup: 6 on every side (radius 13 = item radius 7 + 6).\nText stays at 36."
            }
            Zoom { width: 600; MenuMock {} }
            Zoom { MenuMock { after: true } }
        }

        Row {
            spacing: 40
            Caption {
                title: "Album picker"
                before: "Popup: 8 left, 9 top and bottom.\nCheckbox: 4 left, 7.5 top and bottom (33 px row).\nCreate album: icon 16 left, 9 top and bottom.\nTarget button: 0 right, 2.5 top and bottom.\nQuery mode: cover 4 left, 3.5 top and bottom."
                after: "Popup: 6 on every side.\nRows 32 like menu items, with the menu hover fill. Checkbox 7 on every side, cover 24 px, 4 on every side in query mode.\nCreate album becomes a menu row: icon 8, text 36.\nTarget button 2 from the row's edge."
            }
            Zoom { width: 600; PickerMock {} }
            Zoom { PickerMock { after: true } }
        }

        Row {
            spacing: 40
            Caption {
                title: "Toast"
                before: "Icon: 12 left, 10 top and bottom.\nUndo button: 6 right, 5 top and bottom."
                after: "Icon: 10 on every side.\nUndo button: 5 on every side."
            }
            Zoom { width: 600; ToastMock {} }
            Zoom { ToastMock { after: true } }
        }

        Row {
            spacing: 40
            Caption {
                title: "Button with an icon"
                before: "34 px button, 16 px icon: 16 left, 9 top and bottom."
                after: "Icon 9 on every side; text-only buttons keep 16."
            }
            Zoom { width: 600; ButtonMock {} }
            Zoom { ButtonMock { after: true } }
        }

        Row {
            spacing: 40
            Caption {
                title: "Text field with an icon"
                before: "Icon always 11 left. 30 px field: 7 top and bottom; 36 px: 10."
                after: "Icon left = (height - 16) / 2: 7 at 30 px, 8 at 32, 10 at 36."
            }
            Zoom { width: 600; FieldMock {} }
            Zoom { FieldMock { after: true } }
        }

        Row {
            spacing: 40
            Caption {
                title: "Blacklist pill (search field)"
                before: "Eye: 9 left, 6 top and bottom."
                after: "Eye: 6 on every side; text keeps 9 on the right."
            }
            Zoom { width: 600; PillMock {} }
            Zoom { PillMock { after: true } }
        }

        Row {
            spacing: 40
            Caption {
                title: "Workspace chip (sidebar)"
                before: "Shield: 9 left, 7.5 top and bottom (13 px icon in 28).\nLog-out icon: 7 right, 7 top and bottom (already even)."
                after: "Shield 14 px, 7 on every side, matching the log-out icon."
            }
            Zoom { width: 600; ChipMock {} }
            Zoom { ChipMock { after: true } }
        }

        Row {
            spacing: 40
            Caption {
                title: "Workspace picker row"
                before: "Buttons: 10 right, 13 top and bottom.\nName block: 14 left, about 11 top and bottom."
                after: "13 on both sides: buttons even, the name block close to it."
            }
            Zoom { width: 600; factor: 1.2; Item { width: 468; height: 56; Rectangle { anchors.fill: parent; radius: 10; color: Theme.dialogBg } WorkspaceRowMock {} } }
            Zoom { factor: 1.2; Item { width: 468; height: 56; Rectangle { anchors.fill: parent; radius: 10; color: Theme.dialogBg } WorkspaceRowMock { after: true } } }
        }
    }
}
