pragma Singleton
import QtQuick
import Panbooru

// Toast state, ported from toast.svelte.ts. Render with a `Toaster` placed above the app.
//
//   Toasts.show("Opened in background", { tone: "success",
//       action: { label: "Open", run: function () { ... } } })
//
// options: id (re-showing a visible id replaces it and restarts its timer), tone ("success" default |
// "info"), action {label, run}, anchor {left, top, height} or anchorItem (an Item; the toast sits
// left of it, vertically centred), duration (ms, default 4500).
// Hover or keyboard focus on a toast pauses its timer; after leaving it stays at least 1.5 s.
QtObject {
    id: root

    readonly property ListModel floating: ListModel {}
    readonly property ListModel anchored: ListModel {}
    readonly property int count: floating.count + anchored.count
    readonly property int defaultDuration: Theme.toastDurationMs

    property int _counter: 0
    property var _state: ({})      // id -> { left, since, paused, action }

    readonly property Timer _tick: Timer {
        interval: 100
        repeat: true
        running: root.count > 0
        onTriggered: {
            const now = Date.now();
            const dead = [];
            for (const id in root._state) {
                const st = root._state[id];
                if (st.paused)
                    continue;
                if (now - st.since >= st.left)
                    dead.push(id);
            }
            dead.forEach(id => root.dismiss(id));
        }
    }

    function _find(id) {
        for (const model of [floating, anchored]) {
            for (let i = 0; i < model.count; ++i) {
                if (model.get(i).tid === id)
                    return { model: model, index: i };
            }
        }
        return null;
    }

    function show(message, options) {
        const o = options || {};
        const id = o.id !== undefined ? String(o.id) : "toast-" + (++_counter);
        let anchor = o.anchor;
        if (!anchor && o.anchorItem) {
            const p = o.anchorItem.mapToItem(null, 0, 0);
            anchor = { left: p.x, top: p.y, height: o.anchorItem.height };
        }
        let action = o.action;
        if (!action && o.actionLabel)
            action = { label: o.actionLabel, run: o.onAction };
        const row = {
            tid: id,
            message: String(message),
            tone: o.tone === "info" ? "info" : "success",
            actionLabel: action ? action.label : "",
            anchorLeft: anchor ? anchor.left : 0,
            anchorTop: anchor ? anchor.top : 0,
            anchorHeight: anchor ? anchor.height : 0
        };
        const found = _find(id);
        const target = anchor ? anchored : floating;
        if (found && found.model === target)
            target.set(found.index, row);
        else {
            if (found)
                found.model.remove(found.index);
            target.append(row);
        }
        const s = Object.assign({}, _state);
        s[id] = { left: o.duration !== undefined ? o.duration : defaultDuration, since: Date.now(),
                  paused: false, action: action || null };
        _state = s;
        return id;
    }

    function dismiss(id) {
        const found = _find(id);
        if (found)
            found.model.remove(found.index);
        if (id in _state) {
            const s = Object.assign({}, _state);
            delete s[id];
            _state = s;
        }
    }

    /** Run a toast's action once, then close it. */
    function runAction(id) {
        const st = _state[id];
        dismiss(id);
        if (st && st.action && st.action.run)
            st.action.run();
    }

    /** Hold a toast open while the pointer or focus is on it. */
    function pause(id) {
        const st = _state[id];
        if (!st || st.paused)
            return;
        st.left -= Date.now() - st.since;
        st.paused = true;
    }

    /** Let a held toast run out again, with at least a short grace period. */
    function resume(id) {
        const st = _state[id];
        if (!st || !st.paused)
            return;
        st.left = Math.max(st.left, Theme.toastResumeMinMs);
        st.since = Date.now();
        st.paused = false;
    }

    function clear() {
        floating.clear();
        anchored.clear();
        _state = ({});
    }
}
