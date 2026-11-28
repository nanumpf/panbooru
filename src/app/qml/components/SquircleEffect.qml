import QtQuick
import Panbooru

// The squircle clip shader: renders `source` (any texture provider) inside a superellipse-cornered
// rectangle, fills transparent areas with `backgroundColor`, and draws an optional outline inset
// within the clip (outer edge == clip edge, so no corner fringes and no size change).
// Single pass, no offscreen buffer: cheap enough for hundreds of tiles. Use opaque colors.
ShaderEffect {
    id: root

    property variant source
    property real radius: Theme.squircleRadius
    property real exponent: Theme.squircleExponent
    property color backgroundColor: Theme.tileBg
    property color outlineColor: Theme.favoriteOutline
    property real outlineWidth: 0

    // Uniform names matching shaders/squircle.frag
    property vector2d size: Qt.vector2d(width, height)
    property color bgColor: backgroundColor

    supportsAtlasTextures: false
    blending: true
    vertexShader: "qrc:/shaders/squircle.vert.qsb"
    fragmentShader: "qrc:/shaders/squircle.frag.qsb"
}
