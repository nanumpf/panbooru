pragma Singleton
import QtQuick
import Panbooru

// StyledText helpers for template tokens and preview names.
QtObject {
    function c(color, s) { return "<font color='" + color + "'>" + s + "</font>"; }
    readonly property var cat: ({ artist: Theme.red, character: Theme.green, copyright: Theme.pink,
                                  meta: Theme.yellow, general: Theme.blue })
    /// {name:opts} with faint braces/options and a category color (or muted for non-tag tokens).
    function token(name, opts) {
        const col = cat[name] || Theme.textMuted;
        return c(Theme.textFaint, "{") + c(col, name) + (opts ? c(Theme.textFaint, ":" + opts) : "") + c(Theme.textFaint, "}");
    }
}
