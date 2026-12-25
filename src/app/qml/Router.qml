pragma Singleton
import QtQuick

// In-app page routing (replaces browser URLs). Pages: "boot", "explore",
// "albums", "album" ({id}), "favorites", "saved", "settings".
// Exploration history inside the Explore page is separate (core navigation port); Shell.back()
// and Shell.forward() step through both in the order they happened.
QtObject {
    id: router

    property string page: "boot"
    property var params: ({})
    property var history: []
    /** Pages left by back(), newest last; go() clears it. */
    property var future: []
    /** The page shown was reached by back() or forward(), not by a new navigation. */
    property bool returned: false

    signal navigated(string page, var params)

    function go(next, nextParams) {
        if (page !== "boot")
            history = history.concat([{ page: page, params: params }]);
        future = [];
        returned = false;
        page = next;
        params = nextParams || {};
        navigated(page, params);
    }

    // Replace without a history entry (redirects).
    function replace(next, nextParams) {
        returned = false;
        page = next;
        params = nextParams || {};
        navigated(page, params);
    }

    // Back one page; forward() returns to the page left.
    function back() {
        if (history.length === 0)
            return false;
        future = future.concat([{ page: page, params: params }]);
        return drop();
    }

    // Back one page without a forward entry (the page left was closed or deleted).
    function drop() {
        if (history.length === 0)
            return false;
        const last = history[history.length - 1];
        history = history.slice(0, history.length - 1);
        returned = true;
        page = last.page;
        params = last.params;
        navigated(page, params);
        return true;
    }

    function forward() {
        if (future.length === 0)
            return false;
        const next = future[future.length - 1];
        future = future.slice(0, future.length - 1);
        history = history.concat([{ page: page, params: params }]);
        returned = true;
        page = next.page;
        params = next.params;
        navigated(page, params);
        return true;
    }

    /** Drop the newest history entry without going there (it no longer exists). */
    function dropBack() {
        if (history.length > 0)
            history = history.slice(0, history.length - 1);
    }

    /** Drop the newest forward entry without going there (it no longer exists). */
    function dropForward() {
        if (future.length > 0)
            future = future.slice(0, future.length - 1);
    }

    function reset(next) {
        history = [];
        future = [];
        replace(next, {});
    }
}
