import QtQuick
import Panbooru
// Helpers that build StyledText spans for RuleEditor lines and search fields.
QtObject {
    function c(color, s) { return "<font color='" + color + "'>" + s + "</font>"; }
    function g(s) { return c(Theme.blue, s); }
    function a(s) { return c(Theme.red, s); }
    function ch(s) { return c(Theme.green, s); }
    function cp(s) { return c(Theme.pink, s); }
    function m(s) { return c(Theme.yellow, s); }
    function neg(s) { return c(Theme.textFaint, "-") + s; }
    function r(s) { return c(Theme.textMuted, "rating:") + c(Theme.textMuted, s); }
    function faint(s) { return c(Theme.textFaint, s); }
}
