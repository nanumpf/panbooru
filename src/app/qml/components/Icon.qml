import QtQuick
import Panbooru

// A Lucide icon from icons/<name>.svg, recolored at runtime. Rasterized at device resolution.
// `color` should be opaque; fade with `opacity` instead.
Item {
    id: root

    property string name
    property int size: Theme.iconSize
    property color color: Theme.text

    implicitWidth: size
    implicitHeight: size
    width: size
    height: size
    Accessible.ignored: true

    Image {
        id: glyph
        visible: false
        width: root.size
        height: root.size
        source: root.name.length > 0 ? "qrc:/qt/qml/Panbooru/icons/" + root.name + ".svg" : ""
        sourceSize: Qt.size(Math.ceil(root.size * Screen.devicePixelRatio),
                            Math.ceil(root.size * Screen.devicePixelRatio))
        asynchronous: false
        cache: true
        smooth: true
        mipmap: false
    }

    ShaderEffect {
        anchors.fill: parent
        visible: glyph.status === Image.Ready
        property variant source: glyph
        property color tint: root.color
        supportsAtlasTextures: false
        vertexShader: "qrc:/shaders/tint.vert.qsb"
        fragmentShader: "qrc:/shaders/tint.frag.qsb"
    }
}
