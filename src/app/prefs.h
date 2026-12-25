#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QVariant>

/// `Prefs` QML singleton: QSettings-backed interface preferences shared by every package.
/// Keys keep the web client's names. `get(key, default)` / `set(key, value)` work for any key;
/// the properties below are the common ones. Every write emits `changed(key)`.
///
///   rowHeight (110..300, default 190, "panbooru-row-height")   thumbnail size
///   sidebarWidth (180..420, default 246, "panbooru-sidebar-width")
///   albumsFolded (bool, default false, "panbooru-albums-folded")   sidebar album section folded
///     to its header
///   nextAfterAdd (bool, default true, "quick/advance")
///   safeModeDefault (bool, default true, "panbooru-safe-mode-default")   pre-selects "Safe mode"
///     when creating a workspace (docs/SAFE-MODE-PLAN.md); only a default
///   squareTiles (bool, default false, "panbooru-square-tiles")   gallery tiles without rounded
///     corners
///   developerMode (bool, default false, "panbooru-developer-mode")   shows Copy MD5 in the viewer
///     and the tile menu
///   blacklistCollectionsMode ("blur" | "hide" | "show", default "blur",
///     "blacklist/collectionsMode")   how albums and favorites treat blacklisted posts
///     (docs/features/tag-blacklist.md, "In albums and favorites"); any other stored value reads
///     as "blur"
///   searchPins (list of "rating", "media", "posted", "order", "booru", "blacklist", default
///     rating and order, "panbooru-search-pins")   filters pinned to the search pill; always
///     known keys only, once each, in that order
///   slideshowInterval (seconds, 1..600, default 5, "slideshow/interval"), slideshowVideosToEnd
///     (bool, default true, "slideshow/videosToEnd"), slideshowLongestVideo (seconds, 10..3600,
///     default 120, "slideshow/longestVideo")   the viewer's slideshow (docs/features/slideshow.md)
class Prefs : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int rowHeight READ rowHeight WRITE setRowHeight NOTIFY rowHeightChanged)
    Q_PROPERTY(int sidebarWidth READ sidebarWidth WRITE setSidebarWidth NOTIFY sidebarWidthChanged)
    Q_PROPERTY(bool albumsFolded READ albumsFolded WRITE setAlbumsFolded NOTIFY albumsFoldedChanged)
    Q_PROPERTY(bool nextAfterAdd READ nextAfterAdd WRITE setNextAfterAdd NOTIFY nextAfterAddChanged)
    Q_PROPERTY(bool safeModeDefault READ safeModeDefault WRITE setSafeModeDefault NOTIFY
                   safeModeDefaultChanged)
    Q_PROPERTY(bool squareTiles READ squareTiles WRITE setSquareTiles NOTIFY squareTilesChanged)
    Q_PROPERTY(
        bool developerMode READ developerMode WRITE setDeveloperMode NOTIFY developerModeChanged)
    Q_PROPERTY(QString blacklistCollectionsMode READ blacklistCollectionsMode WRITE
                   setBlacklistCollectionsMode NOTIFY blacklistCollectionsModeChanged)
    Q_PROPERTY(QStringList searchPins READ searchPins WRITE setSearchPins NOTIFY searchPinsChanged)
    Q_PROPERTY(int slideshowInterval READ slideshowInterval WRITE setSlideshowInterval NOTIFY
                   slideshowChanged)
    Q_PROPERTY(bool slideshowVideosToEnd READ slideshowVideosToEnd WRITE setSlideshowVideosToEnd
                   NOTIFY slideshowChanged)
    Q_PROPERTY(int slideshowLongestVideo READ slideshowLongestVideo WRITE setSlideshowLongestVideo
                   NOTIFY slideshowChanged)
public:
    static constexpr auto kBlacklistCollectionsModeKey = "blacklist/collectionsMode";

    /// The filter keys, in the order they are always shown.
    static const QStringList kSearchFilterKeys;

    explicit Prefs(QObject *parent = nullptr) : QObject(parent) {}

    int rowHeight() const;
    int sidebarWidth() const;
    bool albumsFolded() const;
    bool nextAfterAdd() const;
    bool safeModeDefault() const;
    bool squareTiles() const;
    bool developerMode() const;
    QString blacklistCollectionsMode() const;
    QStringList searchPins() const;
    int slideshowInterval() const;
    bool slideshowVideosToEnd() const;
    int slideshowLongestVideo() const;
    void setRowHeight(int v);
    void setSidebarWidth(int v);
    void setAlbumsFolded(bool v);
    void setNextAfterAdd(bool v);
    void setSafeModeDefault(bool v);
    void setSquareTiles(bool v);
    void setDeveloperMode(bool v);
    /// Ignores anything but "blur", "hide" and "show".
    void setBlacklistCollectionsMode(const QString &mode);
    void setSearchPins(const QStringList &pins);
    void setSlideshowInterval(int seconds);
    void setSlideshowVideosToEnd(bool v);
    void setSlideshowLongestVideo(int seconds);

    Q_INVOKABLE QVariant get(const QString &key, const QVariant &fallback = {}) const;
    /// Start a new key with "panbooru-": a backup holds only keys with a known prefix (isOwnSetting
    /// in backup.cpp).
    Q_INVOKABLE void set(const QString &key, const QVariant &value);

signals:
    void changed(const QString &key);
    void rowHeightChanged();
    void sidebarWidthChanged();
    void albumsFoldedChanged();
    void nextAfterAddChanged();
    void safeModeDefaultChanged();
    void squareTilesChanged();
    void developerModeChanged();
    void blacklistCollectionsModeChanged();
    void searchPinsChanged();
    /// Any of the slideshow's three, also when written with `set`.
    void slideshowChanged();
};
