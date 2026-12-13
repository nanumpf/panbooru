#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

#include "core/shortcuts.h"

/// `Shortcuts` QML singleton over `core/shortcuts.h` (port of shortcuts.ts) plus the viewer keys.
///
/// Ids: new-search, reopen, close, previous, next, fullscreen, details, favorite, album,
/// download, open-source,
/// open-source-edit, copy-link, play, seek-back, seek-forward, select-all, deselect, remove, undo, dismiss.
/// Custom bindings persist in QSettings ("panbooru-shortcuts", JSON, same shape as the web).
///
///   Keys.onPressed: e => { if (Shortcuts.matches(e, "favorite")) {...; e.accepted = true} }
///
/// - `matches(event, id)`: true when the key event is bound to `id`. Always false while a text
///   field has focus, except for `dismiss` (Escape). So single-key bindings never fire while
///   typing. Always false while `capturing`.
/// - `textFocused`-like check: `isTextFocused()`.
/// - `sequence(id)`: first chord as a QKeySequence string for native menus, "" when the chord has
///   no Ctrl/Alt (a bare key would steal typing). `label(id)`: display text ("⌘A", "Ctrl+A", ...).
/// - `set(id, chord)` -> {ok, conflict}: replaces the binding with one chord; refused (ok=false)
///   when another action already uses it. `clear(id)` unassigns, `reset(id)` restores defaults.
/// - `capture(event)` -> chord map {key, mod, shift, alt} or {} for a bare modifier.
/// - `trigger(id)` emits `triggered(id)`: menu items use it so pages can react without a key event.
/// - Bindings in QML must reference `Shortcuts.revision` to refresh after edits.
class ShortcutsController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Shortcuts)
    QML_SINGLETON
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    /// True while Settings records a new binding: `matches` answers false for every id and the
    /// native menu drops its accelerators, so the pressed combination reaches the capture field.
    Q_PROPERTY(bool capturing READ capturing WRITE setCapturing NOTIFY capturingChanged)
public:
    explicit ShortcutsController(QObject *parent = nullptr);

    int revision() const { return m_revision; }
    bool capturing() const { return m_capturing; }
    void setCapturing(bool capturing);

    Q_INVOKABLE bool matches(QObject *event, const QString &id) const;
    Q_INVOKABLE bool isTextFocused() const;
    Q_INVOKABLE QString sequence(const QString &id) const;
    Q_INVOKABLE QString label(const QString &id) const;
    Q_INVOKABLE QString formatChord(const QVariantMap &chord) const;
    Q_INVOKABLE QVariantList chords(const QString &id) const;
    Q_INVOKABLE QVariantList definitions() const;
    Q_INVOKABLE bool isCustom(const QString &id) const;
    /// The browser userscript `id` needs (definitions() marks it `userscript: true`), or "".
    Q_INVOKABLE QString userscript(const QString &id) const;
    /// Puts userscript(id) on the clipboard; false when there is none.
    Q_INVOKABLE bool copyUserscript(const QString &id) const;
    Q_INVOKABLE QVariantMap capture(QObject *event) const;
    Q_INVOKABLE QString conflictFor(const QString &id, const QVariantMap &chord) const;
    Q_INVOKABLE QVariantMap set(const QString &id, const QVariantMap &chord);
    Q_INVOKABLE void clear(const QString &id);
    Q_INVOKABLE void reset(const QString &id);
    Q_INVOKABLE void trigger(const QString &id) { emit triggered(id); }

signals:
    void changed();
    void capturingChanged();
    void triggered(const QString &id);

private:
    QList<panbooru::core::Chord> chordList(const QString &id) const;
    void load();
    void save();

    panbooru::core::ShortcutMap m_custom;
    int m_revision = 0;
    bool m_capturing = false;
};
