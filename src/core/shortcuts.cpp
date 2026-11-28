#include "core/shortcuts.h"

#include <QJsonArray>
#include <QJsonObject>

namespace panbooru::core
{

namespace
{

QString normalized(const QString &key)
{
    return key.size() == 1 ? key.toLower() : key;
}

std::optional<Chord> chordFrom(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    if (!object.value("key").isString() || !object.value("mod").isBool() ||
        !object.value("shift").isBool() || !object.value("alt").isBool())
        return std::nullopt;
    return Chord{object.value("key").toString(), object.value("mod").toBool(),
                 object.value("shift").toBool(), object.value("alt").toBool()};
}

} // namespace

const ShortcutMap &defaultShortcuts()
{
    static const ShortcutMap defaults{
        {"select-all", {{"a", true, false, false}}},     {"deselect", {{"a", true, true, false}}},
        {"remove", {{"Backspace", true, false, false}}}, {"undo", {{"z", true, false, false}}},
        {"dismiss", {{"Escape", false, false, false}}},  {"favorite", {{"w", false, false, false}}},
        {"album", {{"s", false, false, false}}},
    };
    return defaults;
}

ShortcutMap parseStoredShortcuts(const QJsonValue &stored)
{
    ShortcutMap map;
    if (!stored.isObject())
        return map;
    const QJsonObject object = stored.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (!it.value().isArray())
            continue;
        QList<Chord> chords;
        bool valid = true;
        for (const QJsonValue &item : it.value().toArray()) {
            const auto chord = chordFrom(item);
            if (!chord) {
                valid = false;
                break;
            }
            chords.append(*chord);
        }
        if (valid)
            map.insert(it.key(), chords);
    }
    return map;
}

QJsonValue shortcutsToJson(const ShortcutMap &custom)
{
    QJsonObject object;
    for (auto it = custom.begin(); it != custom.end(); ++it) {
        QJsonArray chords;
        for (const Chord &chord : it.value())
            chords.append(QJsonObject{{"key", chord.key},
                                      {"mod", chord.mod},
                                      {"shift", chord.shift},
                                      {"alt", chord.alt}});
        object.insert(it.key(), chords);
    }
    return object;
}

QList<Chord> chordsFor(const QString &id, const ShortcutMap &custom)
{
    const auto stored = custom.constFind(id);
    if (stored != custom.constEnd())
        return *stored;
    return defaultShortcuts().value(id);
}

bool matchesShortcut(const KeyInput &input, const QString &id, const ShortcutMap &custom)
{
    const QString key = normalized(input.key);
    for (const Chord &chord : chordsFor(id, custom)) {
        if (key == normalized(chord.key) && input.modifier == chord.mod &&
            input.shift == chord.shift && input.alt == chord.alt)
            return true;
    }
    return false;
}

} // namespace panbooru::core
