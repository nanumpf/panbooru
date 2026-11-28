pragma Singleton
import QtQuick

// Escape layering (UI Decisions section 12): each Escape press closes only the topmost layer.
// Anything that can be dismissed (popover, picker, dialog, fullscreen, viewer, inline edit) calls
// push(owner, closeFn) when it opens and remove(owner) when it closes. AppShell maps Escape to
// closeTop(). Pushing an owner that is already registered moves it to the top.
//
//   onOpened: Layers.push(this, () => close())
//   onClosed: Layers.remove(this)
QtObject {
    id: root

    property var _stack: []
    readonly property int depth: _stack.length

    function push(owner, closeFn) {
        const next = _stack.filter(e => e.owner !== owner);
        next.push({ owner: owner, close: closeFn });
        _stack = next;
    }

    function remove(owner) {
        if (_stack.some(e => e.owner === owner))
            _stack = _stack.filter(e => e.owner !== owner);
    }

    function has(owner) {
        return _stack.some(e => e.owner === owner);
    }

    /** Close the top layer. Returns true when a layer was closed. */
    function closeTop() {
        while (_stack.length > 0) {
            const top = _stack[_stack.length - 1];
            _stack = _stack.slice(0, _stack.length - 1);
            if (top.owner === null || top.owner === undefined)
                continue;
            if (top.close)
                top.close();
            return true;
        }
        return false;
    }
}
