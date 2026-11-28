#include "prefs.h"

#include <QSettings>
#include <algorithm>

namespace
{
constexpr auto rowKey = "panbooru-row-height";
constexpr auto sideKey = "panbooru-sidebar-width";
constexpr auto albumKey = "panbooru-album-height";
constexpr auto advanceKey = "quick/advance";
constexpr auto soundsKey = "panbooru-sounds";

int clamped(const char *key, int fallback, int lo, int hi)
{
    bool ok = false;
    const int v = QSettings().value(QLatin1String(key)).toString().toInt(&ok);
    return ok ? std::clamp(v, lo, hi) : fallback;
}

bool flag(const char *key, bool fallback)
{
    const QSettings s;
    if (!s.contains(QLatin1String(key)))
        return fallback;
    const QString v = s.value(QLatin1String(key)).toString();
    return !(v == QLatin1String("0") || v == QLatin1String("false"));
}
} // namespace

int Prefs::rowHeight() const
{
    return clamped(rowKey, 190, 110, 300);
}
int Prefs::sidebarWidth() const
{
    return clamped(sideKey, 246, 180, 420);
}
int Prefs::albumHeight() const
{
    return clamped(albumKey, 160, 70, 600);
}
bool Prefs::nextAfterAdd() const
{
    return flag(advanceKey, true);
}
bool Prefs::interfaceSounds() const
{
    return flag(soundsKey, true);
}

void Prefs::setRowHeight(int v)
{
    set(QLatin1String(rowKey), std::clamp(v, 110, 300));
    emit rowHeightChanged();
}
void Prefs::setSidebarWidth(int v)
{
    set(QLatin1String(sideKey), std::clamp(v, 180, 420));
    emit sidebarWidthChanged();
}
void Prefs::setAlbumHeight(int v)
{
    set(QLatin1String(albumKey), std::clamp(v, 70, 600));
    emit albumHeightChanged();
}
void Prefs::setNextAfterAdd(bool v)
{
    set(QLatin1String(advanceKey), v ? "1" : "0");
    emit nextAfterAddChanged();
}
void Prefs::setInterfaceSounds(bool v)
{
    set(QLatin1String(soundsKey), v ? "1" : "0");
    emit interfaceSoundsChanged();
}

QVariant Prefs::get(const QString &key, const QVariant &fallback) const
{
    const QSettings s;
    return s.contains(key) ? s.value(key) : fallback;
}

void Prefs::set(const QString &key, const QVariant &value)
{
    QSettings().setValue(key, value);
    emit changed(key);
}
