#include "shortcutscontroller.h"

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickItem>
#include <QSettings>

using namespace panbooru::core;

namespace
{
constexpr auto storeKey = "panbooru-shortcuts";

struct Definition {
    const char *id;
    const char *label;
    const char *detail;
};

const QList<Definition> &definitionList()
{
    static const QList<Definition> list{
        {"new-search", "New search", "Create an exploration view and load default results"},
        {"reopen", "Reopen closed view", "Reopen the last closed view or temporary album"},
        {"close", "Close view", "Close the active view or collection context"},
        {"previous", "Previous image", "Previous image, including while zoomed"},
        {"next", "Next image", "Next image, including while zoomed"},
        {"fullscreen", "Fullscreen", "Toggle viewer fullscreen"},
        {"details", "Details", "Toggle the right details sidebar"},
        {"notes", "Notes", "Show or hide translation notes on the open image"},
        {"favorite", "Favorite", "Toggle favorite on the open image or the hovered tile"},
        {"album", "Album picker",
         "Toggle the album picker, or the armed album, for the open image or the hovered tile"},
        {"download", "Download", "Download the original of the open image or the hovered tile"},
        {"open-source", "Open booru page",
         "Open the Gelbooru page of the open image or the hovered tile in the browser"},
        {"open-source-edit", "Edit on booru",
         "Open the Gelbooru page with its tag editor open"},
        {"copy-link", "Copy booru link",
         "Copy the Gelbooru page link of the open image or the hovered tile"},
        {"play", "Play or pause", "Video playback"},
        {"seek-back", "Seek back", "Video backward 10 seconds"},
        {"seek-forward", "Seek forward", "Video forward 10 seconds"},
        {"slideshow", "Slideshow",
         "Start or stop a slideshow in the viewer, or start one from the gallery"},
        {"select-all", "Select all",
         "Select the current query, including results not loaded yet. In a Multi-Booru search, "
         "only the loaded posts"},
        {"deselect", "Deselect all", "Clear the selection and keep multi-select open"},
        {"remove", "Remove from collection",
         "Album or Favorites selection, or the open image. Not available while exploring"},
        {"undo", "Undo", "Take back a quick add, else restore the last removal during its hold"},
        {"dismiss", "Dismiss", "Dismiss the topmost layer"},
    };
    return list;
}

// Shortcuts that only work with a userscript installed in the browser (Settings offers a copy).
QString userscriptPath(const QString &id)
{
    if (id == QLatin1String("open-source-edit"))
        return QStringLiteral(":/userscripts/gelbooru-edit.user.js");
    return {};
}

Chord c(const char *key, bool mod = false, bool shift = false)
{
    return {QString::fromLatin1(key), mod, shift, false};
}

const ShortcutMap &appDefaults()
{
    static const ShortcutMap map = [] {
        ShortcutMap m = defaultShortcuts();
        // Views behave like browser tabs: Cmd+T new, Cmd+Shift+T reopen, Cmd+W close (Ctrl
        // elsewhere). The native File menu follows these bindings.
        m.insert("new-search", {c("t", true)});
        m.insert("reopen", {c("t", true, true)});
        m.insert("close", {c("w", true)});
        m.insert("previous", {c("ArrowLeft"), c("a")});
        m.insert("next", {c("ArrowRight"), c("d")});
        m.insert("fullscreen", {c("f")});
        m.insert("details", {c("i")});
        m.insert("notes", {c("n")});
        m.insert("download", {c("s", true)});
        m.insert("open-source", {c("b")});
        m.insert("open-source-edit", {c("e")});
        m.insert("copy-link", {c("b", false, true)});
        m.insert("play", {c(" ")});
        m.insert("seek-back", {c("j")});
        m.insert("seek-forward", {c("l")});
        m.insert("slideshow", {c("p")});
        return m;
    }();
    return map;
}

QString keyName(int key)
{
    switch (key) {
    case Qt::Key_Escape:
        return "Escape";
    case Qt::Key_Backspace:
        return "Backspace";
    case Qt::Key_Delete:
        return "Delete";
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return "Enter";
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        return "Tab";
    case Qt::Key_Left:
        return "ArrowLeft";
    case Qt::Key_Right:
        return "ArrowRight";
    case Qt::Key_Up:
        return "ArrowUp";
    case Qt::Key_Down:
        return "ArrowDown";
    case Qt::Key_Home:
        return "Home";
    case Qt::Key_End:
        return "End";
    case Qt::Key_PageUp:
        return "PageUp";
    case Qt::Key_PageDown:
        return "PageDown";
    default:
        break;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
        return "F" + QString::number(key - Qt::Key_F1 + 1);
    if (key >= 0x20 && key <= 0x7e)
        return QString(QChar(key)).toLower();
    return {};
}

QString chordKey(const Chord &c)
{
    return QStringLiteral("%1%2%3:%4")
        .arg(c.mod)
        .arg(c.alt)
        .arg(c.shift)
        .arg(c.key.size() == 1 ? c.key.toLower() : c.key);
}

Chord toChord(const QVariantMap &m)
{
    return {m.value("key").toString(), m.value("mod").toBool(), m.value("shift").toBool(),
            m.value("alt").toBool()};
}

QVariantMap toMap(const Chord &c)
{
    return {{"key", c.key}, {"mod", c.mod}, {"shift", c.shift}, {"alt", c.alt}};
}

bool readInput(QObject *event, KeyInput &out)
{
    if (!event)
        return false;
    const int key = event->property("key").toInt();
    const int mods = event->property("modifiers").toInt();
    out.key = keyName(key);
    if (out.key.isEmpty())
        return false;
    // Qt maps Command to ControlModifier on macOS (and the Control key to MetaModifier); the web
    // client treats metaKey || ctrlKey as `mod`, so either counts.
    out.modifier = mods & (Qt::ControlModifier | Qt::MetaModifier);
    out.shift = mods & Qt::ShiftModifier;
    out.alt = mods & Qt::AltModifier;
    return true;
}

QString displayKey(const QString &key)
{
    static const QHash<QString, QString> names{
        {"ArrowLeft", "Left"}, {"ArrowRight", "Right"}, {"ArrowUp", "Up"},
        {"ArrowDown", "Down"}, {" ", "Space"},
    };
    if (names.contains(key))
        return names.value(key);
    return key.size() == 1 ? key.toUpper() : key;
}
} // namespace

ShortcutsController::ShortcutsController(QObject *parent) : QObject(parent)
{
    load();
}

void ShortcutsController::load()
{
    const QString raw = QSettings().value(storeKey).toString();
    m_custom = raw.isEmpty() ? ShortcutMap{}
                             : parseStoredShortcuts(QJsonDocument::fromJson(raw.toUtf8()).object());
}

void ShortcutsController::save()
{
    QSettings settings;
    if (m_custom.isEmpty()) {
        settings.remove(storeKey);
    } else {
        const QJsonObject o = shortcutsToJson(m_custom).toObject();
        settings.setValue(storeKey,
                          QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    }
    ++m_revision;
    emit changed();
}

QList<Chord> ShortcutsController::chordList(const QString &id) const
{
    const auto it = m_custom.constFind(id);
    if (it != m_custom.constEnd())
        return *it;
    return appDefaults().value(id);
}

void ShortcutsController::setCapturing(bool capturing)
{
    if (m_capturing == capturing)
        return;
    m_capturing = capturing;
    emit capturingChanged();
}

bool ShortcutsController::isTextFocused() const
{
    auto *item = qobject_cast<QQuickItem *>(QGuiApplication::focusObject());
    return item && item->flags().testFlag(QQuickItem::ItemAcceptsInputMethod);
}

bool ShortcutsController::matches(QObject *event, const QString &id) const
{
    if (m_capturing)
        return false;
    KeyInput in;
    if (!readInput(event, in))
        return false;
    if (isTextFocused() && in.key != "Escape")
        return false;
    for (const Chord &chord : chordList(id)) {
        if (chordKey({in.key, in.modifier, in.shift, in.alt}) == chordKey(chord))
            return true;
    }
    return false;
}

QString ShortcutsController::sequence(const QString &id) const
{
    const auto list = chordList(id);
    if (list.isEmpty())
        return {};
    const Chord &ch = list.first();
    if (!ch.mod && !ch.alt)
        return {};
    static const QHash<QString, QString> names{
        {"ArrowLeft", "Left"}, {"ArrowRight", "Right"}, {"ArrowUp", "Up"}, {"ArrowDown", "Down"},
        {" ", "Space"},        {"Escape", "Esc"},       {"Delete", "Del"}, {"Enter", "Return"},
    };
    QStringList parts;
    if (ch.mod)
        parts << "Ctrl";
    if (ch.alt)
        parts << "Alt";
    if (ch.shift)
        parts << "Shift";
    parts << names.value(ch.key, ch.key.size() == 1 ? ch.key.toUpper() : ch.key);
    return parts.join('+');
}

QString ShortcutsController::formatChord(const QVariantMap &map) const
{
    const Chord ch = toChord(map);
    const bool mac = QSysInfo::productType() == "macos";
    QString key = displayKey(ch.key);
    if (mac && ch.key == "Backspace")
        key = QStringLiteral("⌫");
    if (mac) {
        return QString(ch.alt ? "⌥" : "") + (ch.shift ? "⇧" : "") + (ch.mod ? "⌘" : "") + key;
    }
    QStringList parts;
    if (ch.mod)
        parts << "Ctrl";
    if (ch.alt)
        parts << "Alt";
    if (ch.shift)
        parts << "Shift";
    parts << key;
    return parts.join('+');
}

QString ShortcutsController::label(const QString &id) const
{
    QStringList out;
    for (const Chord &ch : chordList(id))
        out << formatChord(toMap(ch));
    return out.join(QStringLiteral(" / "));
}

QVariantList ShortcutsController::chords(const QString &id) const
{
    QVariantList out;
    for (const Chord &ch : chordList(id)) {
        QVariantMap m = toMap(ch);
        m.insert("text", formatChord(m));
        out << m;
    }
    return out;
}

QVariantList ShortcutsController::definitions() const
{
    QVariantList out;
    for (const Definition &d : definitionList())
        out << QVariantMap{{"id", d.id},
                           {"label", d.label},
                           {"detail", d.detail},
                           {"userscript", !userscriptPath(QString::fromLatin1(d.id)).isEmpty()}};
    return out;
}

QString ShortcutsController::userscript(const QString &id) const
{
    const QString path = userscriptPath(id);
    if (path.isEmpty())
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

bool ShortcutsController::copyUserscript(const QString &id) const
{
    const QString text = userscript(id);
    if (text.isEmpty() || !qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        return false;
    QGuiApplication::clipboard()->setText(text);
    return true;
}

bool ShortcutsController::isCustom(const QString &id) const
{
    return m_custom.contains(id);
}

QVariantMap ShortcutsController::capture(QObject *event) const
{
    KeyInput in;
    if (!readInput(event, in))
        return {};
    return toMap({in.key, in.modifier, in.shift, in.alt});
}

QString ShortcutsController::conflictFor(const QString &id, const QVariantMap &chord) const
{
    const QString want = chordKey(toChord(chord));
    for (const Definition &d : definitionList()) {
        if (id == d.id)
            continue;
        for (const Chord &ch : chordList(d.id))
            if (chordKey(ch) == want)
                return d.id;
    }
    return {};
}

QVariantMap ShortcutsController::set(const QString &id, const QVariantMap &chord)
{
    const QString other = conflictFor(id, chord);
    if (!other.isEmpty())
        return {{"ok", false}, {"conflict", other}};
    const Chord ch = toChord(chord);
    if (appDefaults().value(id) == QList<Chord>{ch})
        m_custom.remove(id);
    else
        m_custom.insert(id, {ch});
    save();
    return {{"ok", true}, {"conflict", QString()}};
}

void ShortcutsController::clear(const QString &id)
{
    m_custom.insert(id, {});
    save();
}

void ShortcutsController::reset(const QString &id)
{
    m_custom.remove(id);
    save();
}
