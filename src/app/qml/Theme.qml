pragma Singleton
import QtQuick
import Panbooru

// Visual tokens, mirrored from the web client's routes/layout.css (read-only reference).
// Change these only for token tasks; components read every color and size from here.
QtObject {
    // Surfaces
    readonly property color background: "#0c0d10"
    readonly property color text: "#dddde3"
    readonly property color textDim: "#9a9aa6"
    readonly property color focus: "#a4bbdf"

    // Accents
    readonly property color red: "#eb8492"
    readonly property color green: "#99c8a3"
    readonly property color blue: "#8fb5e5"
    readonly property color pink: "#dcb0cf"
    readonly property color yellow: "#dbca91"

    // Typography (13px/1.45 system font)
    readonly property int fontSize: 13
    readonly property real lineHeight: 1.45
    readonly property string fontFamily: Qt.platform.os === "osx" ? ".AppleSystemUIFont" : "sans-serif"

    // Layout defaults (persisted values live in QSettings)
    readonly property int sidebarWidth: 246
    readonly property int sidebarMin: 180
    readonly property int sidebarMax: 420
    // Sidebar grid: the list sits sidebarInset from the edge. In every row the icon (or cover)
    // column starts at navIconX and is navIconSlot wide, and text starts at navTextX. A 25 px
    // cover sits 3 px from the row's highlight on every side; a 15 px icon centred in the same
    // column sits 8 px from it on every side. The compact layout's taller rows move both columns
    // in by 8 px, so a cover has 11 px on every side there.
    readonly property int sidebarInset: 8
    readonly property int navIconX: Shell.compact ? 11 : 3
    readonly property int navIconSlot: 25
    readonly property int navTextX: Shell.compact ? 44 : 36
    readonly property int rightPanelWidth: 310
    readonly property int rowHeight: Shell.compact ? 120 : 190
    /// Minimum height of anything tappable in the compact (phone) layout; 0 otherwise, so
    /// `Math.max(height, Theme.touchTarget)` leaves desktop sizes alone.
    readonly property int touchTarget: Shell.compact ? 48 : 0
    /// How large a button's fill is drawn inside its touch size in the compact layout.
    readonly property int touchFill: 40
    /// The y that centres `inner` in `outer` as anchors.verticalCenter does (on whole
    /// pixels), for items that are only centred in one of the two layouts.
    function centred(outer, inner) {
        const half = v => Math.ceil(Math.floor(v) / 2);
        return half(outer) - half(inner);
    }
    readonly property int thumbnailGap: 4
    readonly property int iconSize: 18

    // Motion
    readonly property int viewerMorphMs: 420
    /// cubic-bezier(0.16, 1, 0.3, 1) as an Easing.BezierSpline curve.
    readonly property var viewerMorphCurve: [0.16, 1, 0.3, 1, 1, 1]
    readonly property int fastMs: 150

    // --- UI kit tokens (from routes/layout.css) ---
    // Surfaces
    readonly property color popupBg: "#1c2028"
    readonly property color popupBorder: "#363c49"
    readonly property color popupHover: "#303848"
    readonly property color popupActive: "#354259"
    readonly property color separator: "#343c48"
    readonly property color dialogBg: "#191e28"
    readonly property color dialogBorder: "#3a4250"
    readonly property color scrim: "#99000000"
    readonly property color fieldBg: "#10141d"
    readonly property color fieldBorder: "#343d4d"
    readonly property color toolbarBg: "#22262e"
    readonly property color toolbarBorder: "#30353e"
    readonly property color tileBg: "#191e25"
    readonly property color glassBg: "#14171b"
    readonly property color glassBorder: "#12ffffff"
    /// `.glass` fill (#14171b87) for controls floating over the viewer.
    readonly property color viewerGlass: "#8714171b"

    // Controls
    readonly property color buttonBg: "#2c3442"
    readonly property color buttonHover: "#38424f"
    readonly property color buttonPressed: "#242b37"
    readonly property color primaryBg: "#c4d0e4"
    readonly property color primaryHover: "#d3ddee"
    readonly property color primaryText: "#182032"
    readonly property color accent: "#bcc9e4"
    readonly property color queryOr: "#b7a6ef"   // `{`, `}`, `~` of OR groups in search fields
    readonly property color danger: "#ef9ba7"
    readonly property color dangerBg: "#3a2429"
    readonly property color dangerHover: "#4a2d33"
    readonly property color textMuted: "#8f99aa"
    readonly property color textFaint: "#717a8b"
    readonly property color iconHover: "#252b36"
    readonly property color trackBg: "#2c3442"

    // Toasts
    readonly property color toastInfoBorder: "#363c49"
    readonly property color toastInfoBg: "#1c2028"
    readonly property color toastInfoAccent: blue
    readonly property color toastSuccessBorder: "#6678bf93"
    readonly property color toastSuccessBg: "#15241c"
    readonly property color toastSuccessAccent: "#7fd6a2"
    readonly property int toastDurationMs: 4500
    readonly property int toastResumeMinMs: 1500
    readonly property int toastSlideMs: 260

    // Background tasks (sidebar bar and its popover)
    readonly property color taskCardBg: "#08ffffff"
    readonly property color taskFailedBg: "#14e07a86"
    readonly property color taskFailedBorder: "#24e07a86"
    readonly property color taskTitle: "#dfe3ea"
    readonly property color taskIcon: "#b4bccb"
    /// Bar caption when hovered or open, and plain task button text.
    readonly property color taskText: "#d5dae4"
    /// Bar caption at rest, and quiet task button text.
    readonly property color taskTextSoft: "#a5a9b4"
    readonly property color taskButtonBg: "#262c37"
    readonly property color taskButtonBorder: "#3a4252"
    readonly property color meterTrack: "#292f3c"
    readonly property color meterRunning: "#9cb5dd"
    readonly property color meterPaused: "#7c8699"
    readonly property color meterFailed: "#e07a86"
    readonly property color meterDone: "#86ba96"

    // Geometry
    readonly property int radiusControl: 8
    readonly property int radiusField: 9
    readonly property int radiusMenuItem: 7
    readonly property int radiusPopup: 13
    readonly property int radiusDialog: 18
    readonly property int radiusToolbar: 14
    readonly property int controlHeight: 34
    readonly property int iconButtonSize: 32
    // Even padding: popups pad the same on every side (radiusPopup = radiusMenuItem + 6). In a
    // menu row a leading icon is centred in a square as tall as the row, so it sits
    // (menuRowHeight - menuIconSize) / 2 = 8 from the row's left, top and bottom; text starts
    // at menuTextX.
    readonly property int popupPadding: 6
    readonly property int menuRowHeight: 32
    readonly property int menuIconSize: 16
    readonly property int menuTextX: 36
    readonly property int focusRingWidth: 2
    readonly property int focusRingOffset: 3
    // Squircle thumbnails: corner radius and the superellipse exponent that matches the web
    // client's cubic (control 0.75) path.
    readonly property real squircleRadius: 23
    readonly property real squircleExponent: 2.8
    // Gallery tile corners: the squircle, or square when Settings > Gallery turns rounding off.
    readonly property real tileRadius: Prefs.squareTiles ? 0 : squircleRadius
    readonly property color favoriteOutline: red
    readonly property int favoriteOutlineWidth: 2

    // Motion
    readonly property int popoverMs: 140
    readonly property int hoverMs: 90
    readonly property int fadeMs: 200
}
