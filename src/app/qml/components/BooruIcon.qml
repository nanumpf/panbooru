import QtQuick
import Panbooru

// A booru's icon: its favicon (`icon`, an image://booru URL from BoorusController), or without
// one (or while it can't be shown) the first letter of `name` on a rounded tile.
// `failed`: in grey, crossed out by one red slash with a clear gap around it.
Item {
    id: root

    property string icon
    property string name
    property int size: 16
    property bool failed: false

    objectName: "booruIcon"
    implicitWidth: size
    implicitHeight: size
    width: size
    height: size
    Accessible.ignored: true

    layer.enabled: failed
    layer.effect: ShaderEffect {
        property color tint: Theme.red
        property real size: root.size * Screen.devicePixelRatio
        vertexShader: "qrc:/shaders/tint.vert.qsb"
        fragmentShader: "qrc:/shaders/slashed.frag.qsb"
    }

    readonly property bool hasImage: icon !== "" && image.status === Image.Ready

    Image {
        id: image
        objectName: "booruImage"
        anchors.fill: parent
        visible: root.hasImage
        source: root.icon
        sourceSize: Qt.size(Math.ceil(root.size * Screen.devicePixelRatio),
                            Math.ceil(root.size * Screen.devicePixelRatio))
        fillMode: Image.PreserveAspectFit
        smooth: true
        asynchronous: false
    }

    Rectangle {
        anchors.fill: parent
        visible: !root.hasImage
        radius: Math.round(root.size / 4)
        color: Theme.popupActive

        Text {
            objectName: "booruLetter"
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: root.name.length > 0 ? root.name.charAt(0).toUpperCase() : ""
            color: Theme.text
            font.pixelSize: Math.round(root.size * 0.6)
            font.weight: Font.Bold
            font.family: Theme.fontFamily
        }
    }
}
