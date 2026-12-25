#include "prefs.h"

#include <QSettings>
#include <algorithm>

namespace
{
constexpr auto rowKey = "panbooru-row-height";
constexpr auto sideKey = "panbooru-sidebar-width";
constexpr auto albumsFoldedKey = "panbooru-albums-folded";
constexpr auto advanceKey = "quick/advance";
constexpr auto safeDefaultKey = "panbooru-safe-mode-default";
constexpr auto squareTilesKey = "panbooru-square-tiles";
constexpr auto developerModeKey = "panbooru-developer-mode";
constexpr auto searchPinsKey = "panbooru-search-pins";
constexpr auto slideshowIntervalKey = "slideshow/interval";
constexpr auto slideshowVideosToEndKey = "slideshow/videosToEnd";
constexpr auto slideshowLongestVideoKey = "slideshow/longestVideo";

bool isCollectionsMode(const QString &mode)
{
    return mode == QLatin1String("blur") || mode == QLatin1String("hide") ||
           mode == QLatin1String("show");
}

int clamped(const char *key, int fallback, int lo, int hi)
{
    bool ok = false;
    const int v = QSettings().value(QLatin1String(key)).toString().toInt(&ok);
    return ok ? std::clamp(v, lo, hi) : fallback;
}

/// The known filter keys in `pins`, once each, in the fixed order.
QStringList normalisedPins(const QStringList &pins)
{
    QStringList out;
    for (const QString &key : Prefs::kSearchFilterKeys)
        if (pins.contains(key))
            out << key;
    return out;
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

const QStringList Prefs::kSearchFilterKeys{
    QStringLiteral("rating"), QStringLiteral("media"), QStringLiteral("posted"),
    QStringLiteral("order"),  QStringLiteral("booru"), QStringLiteral("blacklist")};

int Prefs::rowHeight() const
{
    return clamped(rowKey, 190, 110, 300);
}
int Prefs::sidebarWidth() const
{
    return clamped(sideKey, 246, 180, 420);
}
bool Prefs::albumsFolded() const
{
    return flag(albumsFoldedKey, false);
}
bool Prefs::nextAfterAdd() const
{
    return flag(advanceKey, true);
}
bool Prefs::safeModeDefault() const
{
    return flag(safeDefaultKey, true);
}
bool Prefs::squareTiles() const
{
    return flag(squareTilesKey, false);
}
bool Prefs::developerMode() const
{
    return flag(developerModeKey, false);
}
QString Prefs::blacklistCollectionsMode() const
{
    const QString mode = QSettings().value(QLatin1String(kBlacklistCollectionsModeKey)).toString();
    return isCollectionsMode(mode) ? mode : QStringLiteral("blur");
}
QStringList Prefs::searchPins() const
{
    const QSettings s;
    if (!s.contains(QLatin1String(searchPinsKey)))
        return {QStringLiteral("rating"), QStringLiteral("order")};
    return normalisedPins(s.value(QLatin1String(searchPinsKey)).toStringList());
}
int Prefs::slideshowInterval() const
{
    return clamped(slideshowIntervalKey, 5, 1, 600);
}
bool Prefs::slideshowVideosToEnd() const
{
    return flag(slideshowVideosToEndKey, true);
}
int Prefs::slideshowLongestVideo() const
{
    return clamped(slideshowLongestVideoKey, 120, 10, 3600);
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
void Prefs::setAlbumsFolded(bool v)
{
    if (v == albumsFolded())
        return;
    set(QLatin1String(albumsFoldedKey), v ? "1" : "0");
    emit albumsFoldedChanged();
}
void Prefs::setNextAfterAdd(bool v)
{
    set(QLatin1String(advanceKey), v ? "1" : "0");
    emit nextAfterAddChanged();
}
void Prefs::setSafeModeDefault(bool v)
{
    if (v == safeModeDefault())
        return;
    set(QLatin1String(safeDefaultKey), v ? "1" : "0");
    emit safeModeDefaultChanged();
}
void Prefs::setSquareTiles(bool v)
{
    if (v == squareTiles())
        return;
    set(QLatin1String(squareTilesKey), v ? "1" : "0");
    emit squareTilesChanged();
}
void Prefs::setDeveloperMode(bool v)
{
    if (v == developerMode())
        return;
    set(QLatin1String(developerModeKey), v ? "1" : "0");
    emit developerModeChanged();
}
void Prefs::setBlacklistCollectionsMode(const QString &mode)
{
    if (!isCollectionsMode(mode) || mode == blacklistCollectionsMode())
        return;
    set(QLatin1String(kBlacklistCollectionsModeKey), mode);
    emit blacklistCollectionsModeChanged();
}
void Prefs::setSearchPins(const QStringList &pins)
{
    const QStringList next = normalisedPins(pins);
    if (next == searchPins())
        return;
    set(QLatin1String(searchPinsKey), next);
    emit searchPinsChanged();
}
void Prefs::setSlideshowInterval(int seconds)
{
    seconds = std::clamp(seconds, 1, 600);
    if (seconds != slideshowInterval())
        set(QLatin1String(slideshowIntervalKey), seconds);
}
void Prefs::setSlideshowVideosToEnd(bool v)
{
    if (v != slideshowVideosToEnd())
        set(QLatin1String(slideshowVideosToEndKey), v ? "1" : "0");
}
void Prefs::setSlideshowLongestVideo(int seconds)
{
    seconds = std::clamp(seconds, 10, 3600);
    if (seconds != slideshowLongestVideo())
        set(QLatin1String(slideshowLongestVideoKey), seconds);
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
    if (key.startsWith(QLatin1String("slideshow/")))
        emit slideshowChanged();
}
