import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// "Find on Gelbooru": the window of a running image lookup (ImageLookup), open as long as there is
// one. The looked-up picture on the left, what happens or up to four matches beside it; on a phone
// the matches stand two by two below. Appears and goes at once. Escape, Back and Close cancel.
Popup {
    id: root
    objectName: "lookupDialog"

    parent: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    padding: Shell.compact ? 20 : 26
    enter: null
    exit: null

    readonly property bool choosing: ImageLookup.matches.length > 0
    readonly property real _room: parent ? parent.height - Shell.keyboardHeight - parent.SafeArea.margins.top
                                           - parent.SafeArea.margins.bottom : 0
    width: Math.min(choosing ? 800 : 620, (parent ? parent.width : 620) - (Shell.compact ? 32 : 40))
    height: Math.min(implicitHeight, _room - 32)
    x: ((parent ? parent.width : 0) - width) / 2
    y: (parent ? parent.SafeArea.margins.top : 0) + (_room - height) / 2

    visible: ImageLookup.open
    onOpened: {
        Layers.push(root, () => ImageLookup.close());
        closeButton.forceActiveFocus();
    }
    onClosed: Layers.remove(root)

    function openSettings() {
        ImageLookup.close();
        const params = { section: "image-lookup" };
        if (Router.page === "settings")
            Router.replace("settings", params);
        else
            Shell.go("settings", params);
    }

    Connections {
        target: ImageLookup
        function onPostFound(id) { Shell.openFoundPost(id); }
        // A better place for the keyboard than Close, once there is one.
        function onChanged() {
            if (root.opened && !ImageLookup.busy && ImageLookup.action !== "")
                actionButton.forceActiveFocus();
        }
    }
    Connections {
        target: Workspace
        function onWorkspaceLeft() { ImageLookup.close(); }
        function onWorkspaceEntered() { ImageLookup.close(); }
    }

    Overlay.modal: Rectangle { color: Theme.scrim }

    background: PopupSurface {
        radius: Theme.radiusDialog
        color: Theme.dialogBg
        border.color: Theme.dialogBorder
        shadowStrength: 0.6
    }

    contentItem: FocusScope {
        implicitHeight: heading.height + 16 + body.height + 20 + footer.height
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Escape)
                ImageLookup.close();
            else if (!event.matches(StandardKey.Paste) || !ImageLookup.paste())
                return;
            event.accepted = true;
        }

        // Another image dropped while the window is open replaces the lookup. The window covers the
        // page's own drop zone, so this one lies over both.
        LookupDropZone {
            parent: root.parent
            anchors.fill: parent
            z: 1
            visible: root.visible
        }

        Text {
            id: heading
            textFormat: Text.PlainText
            width: parent.width
            text: qsTr("Find on Gelbooru")
            color: "#e4e8f0"
            font.pixelSize: 19
            font.weight: Font.Medium
            font.family: Theme.fontFamily
            Accessible.role: Accessible.Heading
        }

        Flickable {
            id: scroller
            anchors.top: heading.bottom
            anchors.topMargin: 16
            anchors.bottom: footer.top
            anchors.bottomMargin: 20
            width: parent.width
            contentWidth: width
            contentHeight: body.height
            interactive: contentHeight > height + 1
            clip: interactive
            boundsBehavior: Flickable.StopAtBounds

            Item {
                id: body
                width: scroller.width
                readonly property real gap: Shell.compact ? 16 : 22
                height: Shell.compact && root.choosing ? grid.y + grid.height
                                                       : Math.max(picture.height, root.choosing ? grid.y + grid.height : status.height)

                SquircleImage {
                    id: picture
                    objectName: "lookupPicture"
                    width: Shell.compact ? 112 : 168
                    height: Shell.compact ? 150 : 224
                    placeholderColor: Theme.fieldBg
                    cache: false
                    source: ImageLookup.picture
                    sourceSize: Qt.size(336, 448)
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("The image to find")
                    Icon {
                        anchors.centerIn: parent
                        visible: ImageLookup.picture === "" && !ImageLookup.busy
                        name: ImageLookup.video ? "film" : "image"
                        size: 24
                        color: Theme.textMuted
                    }
                    VideoBadge { visible: ImageLookup.video && ImageLookup.picture !== "" }
                }

                // What happens, or what came of it.
                Row {
                    id: status
                    visible: !root.choosing
                    x: picture.width + body.gap
                    width: parent.width - x
                    y: Math.max(0, (picture.height - height) / 2)
                    spacing: 12
                    Spinner {
                        id: spinner
                        running: ImageLookup.busy
                        size: 18
                        y: 1
                    }
                    Column {
                        width: parent.width - (spinner.visible ? spinner.width + parent.spacing : 0)
                        spacing: 6
                        Text {
                            objectName: "lookupMessage"
                            textFormat: Text.PlainText
                            width: parent.width
                            text: ImageLookup.message
                            color: ImageLookup.error ? Theme.danger : Theme.text
                            font.pixelSize: 15
                            font.family: Theme.fontFamily
                            wrapMode: Text.Wrap
                            Accessible.role: ImageLookup.error ? Accessible.AlertMessage : Accessible.StaticText
                        }
                        Text {
                            objectName: "lookupDetail"
                            textFormat: Text.PlainText
                            visible: text !== ""
                            width: parent.width
                            text: ImageLookup.detail
                            color: Theme.textMuted
                            font.pixelSize: Theme.fontSize
                            font.family: Theme.fontFamily
                            wrapMode: Text.Wrap
                        }
                    }
                }

                Text {
                    id: matchesLabel
                    visible: root.choosing
                    textFormat: Text.PlainText
                    x: picture.width + body.gap
                    y: Shell.compact ? (picture.height - height) / 2 : 0
                    width: parent.width - x
                    text: ImageLookup.message
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                    wrapMode: Text.Wrap
                }
                Grid {
                    id: grid
                    visible: root.choosing
                    readonly property real cell: (width - (columns - 1) * columnSpacing) / columns
                    x: Shell.compact ? 0 : matchesLabel.x
                    y: Shell.compact ? picture.height + 16 : matchesLabel.height + 12
                    width: parent.width - x
                    columns: Shell.compact || body.width < 640 ? 2 : 4
                    columnSpacing: 10
                    rowSpacing: 14
                    Repeater {
                        model: ImageLookup.matches
                        delegate: MatchTile { width: grid.cell }
                    }
                }
            }
        }

        Item {
            id: footer
            anchors.bottom: parent.bottom
            width: parent.width
            height: closeButton.height
            Text {
                objectName: "lookupSearchesLeft"
                textFormat: Text.PlainText
                visible: !ImageLookup.busy && ImageLookup.action === "" && !ImageLookup.error
                         && ImageLookup.searchesLeft >= 0
                anchors.verticalCenter: parent.verticalCenter
                width: buttons.x - 12
                text: ImageLookup.searchesLeft === 1 ? qsTr("1 SauceNAO search left today")
                                                     : qsTr("%1 SauceNAO searches left today").arg(ImageLookup.searchesLeft)
                color: Theme.textFaint
                font.pixelSize: 12
                font.family: Theme.fontFamily
                wrapMode: Text.Wrap
            }
            Row {
                id: buttons
                anchors.right: parent.right
                spacing: 8
                PbButton {
                    id: actionButton
                    objectName: "lookupAction"
                    visible: ImageLookup.action !== ""
                    variant: "primary"
                    text: ImageLookup.action === "settings" ? qsTr("Open Settings") : qsTr("Retry")
                    onClicked: ImageLookup.action === "settings" ? root.openSettings() : ImageLookup.retry()
                }
                PbButton {
                    id: closeButton
                    objectName: "lookupClose"
                    text: qsTr("Close")
                    onClicked: ImageLookup.close()
                }
            }
        }
    }

    component VideoBadge: Rectangle {
        x: 10
        y: parent.height - height - 10
        width: 28
        height: 22
        radius: 7
        color: "#b310131c"
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("Video")
        Icon { anchors.centerIn: parent; name: "play"; size: 13; color: "white" }
    }

    component MatchTile: AbstractButton {
        id: tile
        required property var modelData
        objectName: "lookupMatch"
        hoverEnabled: true
        Accessible.name: qsTr("Post %1, %2% similar").arg(modelData.id).arg(modelData.similarity)
        onClicked: {
            const id = modelData.id;
            ImageLookup.close();
            Shell.openFoundPost(id);
        }
        contentItem: Column {
            spacing: 4
            SquircleImage {
                width: parent.width
                height: Math.round(width * 1.2)
                source: Api.image(MediaLogic.thumbPath(tile.modelData.post, false))
                outlined: tile.hovered
                outlineColor: Theme.focus
                VideoBadge { visible: tile.modelData.video }
                FocusRing { baseRadius: Theme.squircleRadius; shown: tile.visualFocus }
            }
            Text {
                textFormat: Text.PlainText
                topPadding: 4
                text: tile.modelData.similarity + "%"
                color: Theme.text
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: tile.modelData.width + " × " + tile.modelData.height
                color: Theme.textFaint
                font.pixelSize: 11
                font.family: Theme.fontFamily
                elide: Text.ElideRight
            }
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
}
