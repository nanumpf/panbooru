import QtQuick
import QtQuick.Effects
import Panbooru

// Rounded, near-opaque floating surface with a soft shadow (popovers, menus, dialogs, toasts).
// Qt Quick has no cheap backdrop blur, so the fill is the web client's 97% opaque tint.
Rectangle {
    id: root
    property bool shadow: true
    property real shadowStrength: 0.45

    radius: Theme.radiusPopup
    color: Theme.popupBg
    border.width: 1
    border.color: Theme.popupBorder
    antialiasing: true

    layer.enabled: shadow
    layer.effect: MultiEffect {
        shadowEnabled: true
        shadowColor: "black"
        shadowOpacity: root.shadowStrength
        shadowBlur: 1.0
        shadowVerticalOffset: 14
        shadowScale: 1.0
        autoPaddingEnabled: true
    }
}
