import QtQuick
import Panbooru
import "../kit"

// Side panel variant: a "Related" card between details and tags. Shows the family (parent
// marked) and, when the post is in a pool, the pool row with a Read button.
ViewerFrame {
    id: frame
    hue: 0.08; seed: 41; aspect: 0.7
    panelWidth: 310

    component Label: Text {
        color: "#c6cdd8"; font.pixelSize: 11; font.weight: Font.DemiBold; font.family: Theme.fontFamily
    }

    panel: Item {
        anchors.fill: parent
        Column {
            x: 0; y: 64
            width: 302
            spacing: 8
            DetailsPanel {
                width: parent.width
                post: ({ width: 1600, height: 2286, rating: "general", score: 41, postedAt: 1795000000000, fileSize: 1834000 })
            }
            ViewerGlass {
                width: parent.width
                radius: 14
                height: rel.implicitHeight + 36
                Column {
                    id: rel
                    x: 18; y: 18
                    width: parent.width - 36
                    spacing: 10
                    Label { text: qsTr("Related") }
                    Row {
                        spacing: 6
                        Repeater {
                            model: [
                                { hue: 0.08, seed: 40, parent: true },
                                { hue: 0.08, seed: 41, current: true },
                                { hue: 0.10, seed: 42 },
                                { hue: 0.06, seed: 43 }
                            ]
                            Item {
                                required property var modelData
                                width: 56; height: 76
                                Tile {
                                    anchors.fill: parent
                                    hue: modelData.hue; seed: modelData.seed; light: 0.5
                                    radius: 11
                                }
                                Rectangle {
                                    visible: !!modelData.current
                                    anchors.fill: parent; anchors.margins: -3
                                    radius: 13; color: "transparent"
                                    border.width: 2; border.color: "white"
                                }
                            }
                        }
                    }
                    Row {
                        spacing: 6
                        Text { text: qsTr("Parent"); color: Theme.textMuted; font.pixelSize: 10; font.family: Theme.fontFamily; width: 56; horizontalAlignment: Text.AlignHCenter }
                        Text { text: qsTr("3 children"); color: Theme.textFaint; font.pixelSize: 10; font.family: Theme.fontFamily; leftPadding: 4 }
                    }
                    Rectangle { width: parent.width; height: 1; color: "#1affffff" }
                    // Pool row.
                    Item {
                        width: parent.width; height: 34
                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 2
                            Text { text: qsTr("Pool"); color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
                            Text { text: "Rainy day short comic"; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily; width: 150; elide: Text.ElideRight }
                        }
                        Text {
                            anchors.right: readBtn.left; anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("4 of 12"); color: Theme.textMuted; font.pixelSize: 11; font.family: Theme.fontFamily
                        }
                        Rectangle {
                            id: readBtn
                            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                            width: readRow.width + 20; height: 28; radius: 8
                            color: "#1fffffff"
                            Row {
                                id: readRow
                                anchors.centerIn: parent
                                spacing: 6
                                Icon { name: "book-image"; size: 14; color: "white"; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: qsTr("Read"); color: "white"; font.pixelSize: 12; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
                            }
                        }
                    }
                }
            }
            TagPanel {
                width: parent.width
                groups: [
                    { label: "Artist", category: "artist", tags: [{ name: "a", display: "example_artist", count: 412 }] },
                    { label: "Copyright", category: "copyright", tags: [{ name: "b", display: "original", count: 1210443 }] },
                    { label: "Metadata", category: "metadata", tags: [
                        { name: "c", display: "comic", count: 402118 },
                        { name: "d", display: "highres", count: 5012332 } ] },
                    { label: "General", category: "general", tags: [
                        { name: "e", display: "1girl", count: 7011220 },
                        { name: "f", display: "umbrella", count: 120443 },
                        { name: "g", display: "rain", count: 98012 },
                        { name: "h", display: "speech_bubble", count: 351002 } ] }
                ]
            }
        }
    }
}
