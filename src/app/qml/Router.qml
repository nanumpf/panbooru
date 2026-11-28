pragma Singleton
import QtQuick

// In-app page routing (replaces browser URLs). Pages: "boot", "setup", "login", "explore",
// "albums", "album" ({id}), "favorites", "saved", "settings".
// Exploration history inside the Explore page is separate (core navigation port).
QtObject {
    id: router

    property string page: "boot"
    property var params: ({})
    property var history: []

    signal navigated(string page, var params)

    function go(next, nextParams) {
        if (page !== "boot" && page !== "login" && page !== "setup")
            history = history.concat([{ page: page, params: params }]);
        page = next;
        params = nextParams || {};
        navigated(page, params);
    }

    // Replace without a history entry (auth transitions, redirects).
    function replace(next, nextParams) {
        page = next;
        params = nextParams || {};
        navigated(page, params);
    }

    function back() {
        if (history.length === 0)
            return false;
        const last = history[history.length - 1];
        history = history.slice(0, history.length - 1);
        page = last.page;
        params = last.params;
        navigated(page, params);
        return true;
    }

    function reset(next) {
        history = [];
        replace(next, {});
    }
}
