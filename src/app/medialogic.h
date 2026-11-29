#pragma once

#include <QDateTime>
#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

#include "core/playback.h"
#include "core/prefetch.h"
#include "core/tagmeta.h"

/// Small QML-facing helpers over the pure `core/` ports. Singleton `MediaLogic` in module
/// `Panbooru`; every method is stateless unless noted. Maps use the web client's field names.
///
/// Posted dates (`posteddate`, `postedwindow`); days are local `YYYY-MM-DD` strings, "" = open
///   isCivilDate(day), today(), shiftDay(day, n), civilDay(unixMs)
///   dateToken("date:2024-05..2024-07") -> {from?, to?} or null (token stays in the query)
///   rangeInverted(from, to), datePresets(today) -> [{label, from, to}]
///   postedSummary(from, to) -> {text, active, inverted}   text e.g. "May 1, 2024 – May 31, 2024"
///   dayStartMs(day, after), zonedDayStartMs(day, timeZone, after), clientTimeZone(),
///   validTimeZone(name) -> name or ""
///   postedWindowTags(fromId, toId) -> ["id:>=N", "id:<M"];  boundFraction(progress) -> 0..1
///   shouldPrefetchWindow(from, to), dateBoundsRequestBody(from, to) -> JSON string (uses the
///   client zone)
/// Tags (`tagmeta`)
///   groupTags(names, meta) -> [{category, label, tags: [{name, display, count|null}]}]
///   where `meta` maps name -> {category, count}; unknown categories fall under "general".
///   tagDisplayName(name)
/// Media types (`playable`)
///   playable(type), isAnimatedMedia(type), mediaTypeForPath(path)
/// Playback (`playback`; QSettings keys "panbooru.volume"/"panbooru.muted", positions per session)
///   readPlaybackPreference() -> {volume, muted}   (never-stored volume reads as 1)
///   writePlaybackPreference(volume, muted), savedPosition(id) -> seconds or null,
///   savePosition(id, seconds)
/// Prefetch (`prefetch`; QSettings keys "panbooru-preload-count"/"panbooru-viewer-size")
///   preloadCount(), viewerSize() -> "sample"|"original", neighborOffsets(direction, count)
///   mediaBaseFor(post, library), warmPlan(post, library) -> [{method, url}] for one post
///   neighborWarmPlan(posts, id, direction, library) -> [{postId, tags, requests}] in warm
///   order for the open post and its neighbors (posts need id, mediaRef, kind, mediaType, tags)
///   claimWarm(requests) -> the requests not yet issued this session (issue exactly those)
/// Outlines and tile shapes (`outline`, `squircle`)
///   outlineRings(width, height, [{key, color, label?}]) -> [{key, label, stroke, colorPath,
///   shadePath}] (SVG path strings); squirclePath(w, h, radius), favoriteOutline(w, h),
///   selectionOutline(w, h, stroke)
/// Viewer morph (`viewermorph`); rects are {left, top, width, height}
///   morphTileGeometry(tile, display, radius) -> {tx, ty, scale, insetX, insetY, clipWidth,
///   clipHeight, clipRadius}; flipTransform(from, to), morphFromOrigin(origin, placed, size)
///   -> {tx, ty, sx, sy}; morphMs, backdropEdge/Blur
/// Gallery scroll (`galleryscroll`)
///   galleryScrollDelta(rowTop, rowBottom, viewTop, viewBottom) -> px to add to the scroll
///   position (0 when within half a pixel); see also JustifiedRowsModel.centeredContentY.
class MediaLogic : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int morphMs READ morphMs CONSTANT)
    Q_PROPERTY(QString morphEase READ morphEase CONSTANT)
    Q_PROPERTY(int backdropEdge READ backdropEdge CONSTANT)
    Q_PROPERTY(int backdropBlur READ backdropBlur CONSTANT)

public:
    explicit MediaLogic(QObject *parent = nullptr);

    int morphMs() const;
    QString morphEase() const;
    int backdropEdge() const;
    int backdropBlur() const;

    // Posted dates.
    Q_INVOKABLE bool isCivilDate(const QString &day) const;
    Q_INVOKABLE QString today() const;
    Q_INVOKABLE QString shiftDay(const QString &day, int count) const;
    Q_INVOKABLE QString civilDay(double unixMs) const;
    Q_INVOKABLE QVariant dateToken(const QString &token) const;
    Q_INVOKABLE bool rangeInverted(const QString &from, const QString &to) const;
    Q_INVOKABLE QVariantList datePresets(const QString &today) const;
    Q_INVOKABLE QVariantMap postedSummary(const QString &from, const QString &to) const;
    Q_INVOKABLE double dayStartMs(const QString &day, bool after = false) const;
    Q_INVOKABLE double zonedDayStartMs(const QString &day, const QString &timeZone,
                                       bool after = false) const;
    Q_INVOKABLE QString clientTimeZone() const;
    Q_INVOKABLE QString validTimeZone(const QString &name) const;
    Q_INVOKABLE QStringList postedWindowTags(const QVariant &fromId, const QVariant &toId) const;
    Q_INVOKABLE double boundFraction(const QVariantMap &progress) const;
    Q_INVOKABLE bool shouldPrefetchWindow(const QString &from, const QString &to) const;
    Q_INVOKABLE QString dateBoundsRequestBody(const QString &from, const QString &to) const;

    // Tags.
    Q_INVOKABLE QVariantList groupTags(const QStringList &names, const QVariantMap &meta) const;
    Q_INVOKABLE QString tagDisplayName(const QString &name) const;

    // Media types and playback.
    Q_INVOKABLE bool playable(const QString &type) const;
    Q_INVOKABLE bool isAnimatedMedia(const QString &type) const;
    Q_INVOKABLE QString mediaTypeForPath(const QString &path) const;
    Q_INVOKABLE QVariantMap readPlaybackPreference() const;
    Q_INVOKABLE void writePlaybackPreference(double volume, bool muted) const;
    Q_INVOKABLE QVariant savedPosition(const QString &id) const;
    Q_INVOKABLE void savePosition(const QString &id, double seconds);

    // Prefetch.
    Q_INVOKABLE int preloadCount() const;
    Q_INVOKABLE QString viewerSize() const;
    Q_INVOKABLE QList<int> neighborOffsets(double direction, double count) const;
    Q_INVOKABLE QString mediaBaseFor(const QVariantMap &post, bool library) const;
    /// Gallery thumb / viewer preview path. Remote posts use Gelbooru's own thumbnail as-is
    /// (`previewRef`), like the web client; library items keep the `thumb` derivative.
    Q_INVOKABLE QString thumbPath(const QVariantMap &post, bool library) const;
    /// Gelbooru's own sample image as-is (`sampleRef`) for remote posts; empty when the post has
    /// no distinct sample (the caller then falls back to `?recipe=sample`).
    Q_INVOKABLE QString samplePath(const QVariantMap &post, bool library) const;
    Q_INVOKABLE QVariantList warmPlan(const QVariantMap &post, bool library) const;
    Q_INVOKABLE QVariantList neighborWarmPlan(const QVariantList &posts, const QString &id,
                                              double direction, bool library) const;
    Q_INVOKABLE QVariantList claimWarm(const QVariantList &requests);

    // Outlines and shapes.
    Q_INVOKABLE QVariantList outlineRings(double width, double height,
                                          const QVariantList &outlines, double radius = 23) const;
    Q_INVOKABLE QString squirclePath(double width, double height, double radius = 23) const;
    Q_INVOKABLE QString favoriteOutline(double width, double height) const;
    Q_INVOKABLE QString selectionOutline(double width, double height, double stroke = 3) const;

    // Viewer morph and gallery scroll.
    Q_INVOKABLE QVariantMap morphTileGeometry(const QVariantMap &tile, const QVariantMap &display,
                                              double radius) const;
    Q_INVOKABLE QVariantMap flipTransform(const QVariantMap &from, const QVariantMap &to) const;
    Q_INVOKABLE QVariantMap morphFromOrigin(const QVariantMap &origin, const QVariantMap &placed,
                                            const QVariantMap &size) const;
    Q_INVOKABLE double galleryScrollDelta(double rowTop, double rowBottom, double viewTop,
                                          double viewBottom) const;

private:
    panbooru::core::PlaybackPositions m_positions;
    panbooru::core::WarmedSet m_warmed;
};
