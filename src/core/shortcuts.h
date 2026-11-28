#pragma once

#include <QHash>
#include <QJsonValue>
#include <QList>
#include <QString>

namespace panbooru::core
{

/// Port of `shortcuts.ts`. `key` is a single character (compared case-insensitively) or a named
/// key such as "Escape", "Backspace", "ArrowLeft", using the web client's `KeyboardEvent.key`
/// names. `mod` means Command on macOS and Control elsewhere (Qt's `Ctrl` already maps that way).
struct Chord {
    QString key;
    bool mod = false;
    bool shift = false;
    bool alt = false;

    bool operator==(const Chord &) const = default;
};

/// What a key press looks like to the matcher; the app converts QKeyEvent into it.
/// `modifier` is true when Meta or Control (the platform's primary modifier) is held.
struct KeyInput {
    QString key;
    bool modifier = false;
    bool shift = false;
    bool alt = false;
};

using ShortcutMap = QHash<QString, QList<Chord>>;

/// Built-in bindings: select-all, deselect, remove, undo, dismiss, favorite, album.
const ShortcutMap &defaultShortcuts();

/// Custom bindings from stored JSON (`{id: [{key, mod, shift, alt}]}`). An entry that is not an
/// array of valid chords is ignored for that id (the default applies).
ShortcutMap parseStoredShortcuts(const QJsonValue &stored);
QJsonValue shortcutsToJson(const ShortcutMap &custom);

/// The chords for `id`: the stored list when valid, otherwise the default, otherwise none.
QList<Chord> chordsFor(const QString &id, const ShortcutMap &custom);

bool matchesShortcut(const KeyInput &input, const QString &id, const ShortcutMap &custom);

} // namespace panbooru::core
