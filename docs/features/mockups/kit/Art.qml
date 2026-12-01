import QtQuick

// Abstract placeholder "artwork" so mockups never show real library content.
// `hue` (0..1) sets the palette, `seed` varies the composition, `light` the brightness.
Item {
    id: root
    property real hue: 0.6
    property int seed: 1
    property real light: 0.45
    property real sat: 0.45
    function rnd(i) { const x = Math.sin(root.seed * 97.13 + i * 13.7) * 43758.5453; return x - Math.floor(x); }
    clip: true
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.hsla(root.hue, root.sat, root.light + 0.12, 1) }
            GradientStop { position: 1; color: Qt.hsla((root.hue + 0.08) % 1, root.sat * 0.8, root.light - 0.18, 1) }
        }
    }
    Repeater {
        model: 4
        Rectangle {
            required property int index
            readonly property real s: (0.35 + root.rnd(index) * 0.6) * Math.max(root.width, root.height)
            width: s; height: s; radius: s / 2
            x: root.rnd(index + 10) * root.width - s / 2
            y: root.rnd(index + 20) * root.height - s / 2
            color: Qt.hsla((root.hue + (root.rnd(index + 30) - 0.5) * 0.18 + 1) % 1, root.sat,
                           Math.min(0.85, root.light + (root.rnd(index + 40) - 0.4) * 0.35), 0.55)
        }
    }
    // A soft "figure" silhouette for a picture-like read.
    Rectangle {
        width: root.width * 0.34; height: root.height * 0.62; radius: width / 2
        x: root.width * (0.3 + root.rnd(50) * 0.3); y: root.height * 0.42
        color: Qt.hsla((root.hue + 0.5) % 1, root.sat * 0.5, Math.min(0.9, root.light + 0.25), 0.5)
    }
    Rectangle {
        width: root.width * 0.18; height: width; radius: width / 2
        x: root.width * (0.38 + root.rnd(50) * 0.3); y: root.height * 0.24
        color: Qt.hsla((root.hue + 0.5) % 1, root.sat * 0.5, Math.min(0.9, root.light + 0.3), 0.55)
    }
}
