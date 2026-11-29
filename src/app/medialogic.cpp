#include "medialogic.h"

#include "core/galleryscroll.h"
#include "core/outline.h"
#include "core/playable.h"
#include "core/posteddate.h"
#include "core/postedwindow.h"
#include "core/squircle.h"
#include "core/viewermorph.h"

#include <QSettings>

using namespace panbooru::core;

namespace
{

std::optional<QString> storedString(const QSettings &settings, const QString &key)
{
    if (!settings.contains(key))
        return std::nullopt;
    return settings.value(key).toString();
}

MorphRect rectOf(const QVariantMap &map)
{
    return {map.value("left").toDouble(), map.value("top").toDouble(),
            map.value("width").toDouble(), map.value("height").toDouble()};
}

QVariantMap transformMap(const MorphTransform &t)
{
    return {{"tx", t.tx}, {"ty", t.ty}, {"sx", t.sx}, {"sy", t.sy}};
}

QVariantList requestList(const QList<WarmRequest> &requests)
{
    QVariantList out;
    for (const WarmRequest &request : requests)
        out.append(QVariantMap{{"method", request.method}, {"url", request.url}});
    return out;
}

PrefetchPost prefetchPostOf(const QVariantMap &post)
{
    return {post.value("id").toString(), post.value("mediaRef").toString(),
            post.value("kind").toString(), post.value("mediaType").toString(),
            post.value("tags").toStringList()};
}

ViewerSize storedViewerSize()
{
    return parseViewerSize(storedString(QSettings(), QString::fromLatin1(viewerSizeKey)));
}

} // namespace

MediaLogic::MediaLogic(QObject *parent) : QObject(parent) {}

int MediaLogic::morphMs() const
{
    return panbooru::core::morphMs;
}
QString MediaLogic::morphEase() const
{
    return QString::fromLatin1(panbooru::core::morphEase);
}
int MediaLogic::backdropEdge() const
{
    return int(backdropRecipeEdge);
}
int MediaLogic::backdropBlur() const
{
    return int(backdropRecipeBlur);
}

bool MediaLogic::isCivilDate(const QString &day) const
{
    return panbooru::core::isCivilDate(day);
}

QString MediaLogic::today() const
{
    return panbooru::core::civilDay(QDateTime::currentMSecsSinceEpoch());
}

QString MediaLogic::shiftDay(const QString &day, int count) const
{
    return panbooru::core::shiftDay(day, count);
}

QString MediaLogic::civilDay(double unixMs) const
{
    return panbooru::core::civilDay(qint64(unixMs));
}

QVariant MediaLogic::dateToken(const QString &token) const
{
    const auto bound = panbooru::core::dateToken(token);
    if (!bound)
        return {};
    QVariantMap map;
    if (bound->from)
        map.insert("from", *bound->from);
    if (bound->to)
        map.insert("to", *bound->to);
    return map;
}

bool MediaLogic::rangeInverted(const QString &from, const QString &to) const
{
    return panbooru::core::rangeInverted(from, to);
}

QVariantList MediaLogic::datePresets(const QString &today) const
{
    QVariantList out;
    for (const DatePreset &preset : panbooru::core::datePresets(today)) {
        out.append(QVariantMap{{"label", preset.label}, {"from", preset.from}, {"to", preset.to}});
    }
    return out;
}

QVariantMap MediaLogic::postedSummary(const QString &from, const QString &to) const
{
    return {{"text", describeRange(from, to)},
            {"active", !from.isEmpty() || !to.isEmpty()},
            {"inverted", panbooru::core::rangeInverted(from, to)}};
}

double MediaLogic::dayStartMs(const QString &day, bool after) const
{
    return double(panbooru::core::dayStartMs(day, after));
}

double MediaLogic::zonedDayStartMs(const QString &day, const QString &timeZone, bool after) const
{
    return double(panbooru::core::zonedDayStartMs(day, timeZone, after));
}

QString MediaLogic::clientTimeZone() const
{
    return panbooru::core::clientTimeZone();
}

QString MediaLogic::validTimeZone(const QString &name) const
{
    return panbooru::core::validTimeZone(name);
}

QStringList MediaLogic::postedWindowTags(const QVariant &fromId, const QVariant &toId) const
{
    PostedWindow window;
    if (fromId.isValid() && !fromId.isNull())
        window.fromId = fromId.toLongLong();
    if (toId.isValid() && !toId.isNull())
        window.toId = toId.toLongLong();
    return panbooru::core::postedWindowTags(window);
}

double MediaLogic::boundFraction(const QVariantMap &progress) const
{
    WindowProgress p;
    p.span = progress.value("span").toDouble();
    p.startSpan = progress.value("startSpan").toDouble();
    p.phase = progress.value("phase").toString();
    return panbooru::core::boundFraction(p);
}

bool MediaLogic::shouldPrefetchWindow(const QString &from, const QString &to) const
{
    return panbooru::core::shouldPrefetchWindow(from, to);
}

QString MediaLogic::dateBoundsRequestBody(const QString &from, const QString &to) const
{
    return QString::fromUtf8(
        panbooru::core::dateBoundsRequestBody(from, to, panbooru::core::clientTimeZone()));
}

QVariantList MediaLogic::groupTags(const QStringList &names, const QVariantMap &meta) const
{
    QHash<QString, TagMeta> known;
    for (auto it = meta.cbegin(); it != meta.cend(); ++it) {
        const QVariantMap entry = it.value().toMap();
        const QVariant count = entry.value("count");
        known.insert(it.key(),
                     {entry.value("category").toString(),
                      count.isValid() && !count.isNull() ? count.toDouble() : std::nan("")});
    }
    QVariantList out;
    for (const TagGroup &group : panbooru::core::groupTags(names, known)) {
        QVariantList tags;
        for (const GroupedTag &tag : group.tags) {
            tags.append(QVariantMap{{"name", tag.name},
                                    {"display", tag.display},
                                    {"count", tag.count ? QVariant(*tag.count) : QVariant()}});
        }
        out.append(
            QVariantMap{{"category", group.category}, {"label", group.label}, {"tags", tags}});
    }
    return out;
}

QString MediaLogic::tagDisplayName(const QString &name) const
{
    return panbooru::core::tagDisplayName(name);
}

bool MediaLogic::playable(const QString &type) const
{
    return panbooru::core::playable(type);
}

bool MediaLogic::isAnimatedMedia(const QString &type) const
{
    return panbooru::core::isAnimatedMedia(type);
}

QString MediaLogic::mediaTypeForPath(const QString &path) const
{
    return panbooru::core::mediaTypeForPath(path);
}

QVariantMap MediaLogic::readPlaybackPreference() const
{
    const QSettings settings;
    // The web client reads a never-stored volume as 0; the native app starts at full volume.
    std::optional<QString> volume = storedString(settings, QString::fromLatin1(volumeKey));
    if (!volume)
        volume = QStringLiteral("1");
    const PlaybackPreference preference = panbooru::core::readPlaybackPreference(
        volume, storedString(settings, QString::fromLatin1(mutedKey)));
    return {{"volume", preference.volume}, {"muted", preference.muted}};
}

void MediaLogic::writePlaybackPreference(double volume, bool muted) const
{
    QSettings settings;
    const auto [volumeText, mutedText] = serializePlaybackPreference(volume, muted);
    settings.setValue(QString::fromLatin1(volumeKey), volumeText);
    settings.setValue(QString::fromLatin1(mutedKey), mutedText);
}

QVariant MediaLogic::savedPosition(const QString &id) const
{
    const auto saved = m_positions.saved(id);
    return saved ? QVariant(*saved) : QVariant();
}

void MediaLogic::savePosition(const QString &id, double seconds)
{
    m_positions.save(id, seconds);
}

int MediaLogic::preloadCount() const
{
    return parsePreloadCount(storedString(QSettings(), QString::fromLatin1(preloadKey)));
}

QString MediaLogic::viewerSize() const
{
    return storedViewerSize() == ViewerSize::Original ? QStringLiteral("original")
                                                      : QStringLiteral("sample");
}

QList<int> MediaLogic::neighborOffsets(double direction, double count) const
{
    return panbooru::core::neighborOffsets(direction, count);
}

QString MediaLogic::mediaBaseFor(const QVariantMap &post, bool library) const
{
    return panbooru::core::mediaBaseFor(post.value("id").toString(),
                                        post.value("mediaRef").toString(), library);
}

QString MediaLogic::thumbPath(const QVariantMap &post, bool library) const
{
    const QString base = mediaBaseFor(post, library);
    const QString preview = post.value("previewRef").toString();
    if (!library && !preview.isEmpty() && preview != post.value("mediaRef").toString())
        return QStringLiteral("/api/media/") + preview;
    return base.isEmpty() ? QString() : panbooru::core::withRecipe(base, QStringLiteral("thumb"));
}

QString MediaLogic::samplePath(const QVariantMap &post, bool library) const
{
    const QString sample = post.value("sampleRef").toString();
    if (library || sample.isEmpty() || sample == post.value("mediaRef").toString())
        return {};
    return QStringLiteral("/api/media/") + sample;
}

namespace
{
/// The core warm plan addresses derivatives of the original; point thumb/sample requests at
/// Gelbooru's own preview and sample files instead (what the viewer actually loads).
QList<WarmRequest> retarget(const MediaLogic &logic, const QVariantMap &post, bool library,
                            QList<WarmRequest> requests)
{
    const QString base = logic.mediaBaseFor(post, library);
    const QString thumb = panbooru::core::withRecipe(base, QStringLiteral("thumb"));
    const QString sample = panbooru::core::withRecipe(base, QStringLiteral("sample"));
    const QString samplePath = logic.samplePath(post, library);
    for (WarmRequest &r : requests) {
        if (r.url == thumb)
            r.url = logic.thumbPath(post, library);
        else if (r.url == sample && !samplePath.isEmpty())
            r.url = samplePath;
    }
    return requests;
}
} // namespace

QVariantList MediaLogic::warmPlan(const QVariantMap &post, bool library) const
{
    return requestList(retarget(*this, post, library,
                                warmPostPlan(prefetchPostOf(post), library, storedViewerSize()).requests));
}

QVariantList MediaLogic::neighborWarmPlan(const QVariantList &posts, const QString &id,
                                          double direction, bool library) const
{
    QList<PrefetchPost> list;
    QHash<QString, QVariantMap> byId;
    list.reserve(posts.size());
    for (const QVariant &post : posts) {
        const QVariantMap map = post.toMap();
        list.append(prefetchPostOf(map));
        byId.insert(map.value("id").toString(), map);
    }
    QVariantList out;
    for (const PostWarmPlan &plan :
         neighborPlan(list, id, direction, preloadCount(), library, storedViewerSize())) {
        out.append(QVariantMap{
            {"postId", plan.postId},
            {"tags", plan.tags},
            {"requests", requestList(retarget(*this, byId.value(plan.postId), library, plan.requests))}});
    }
    return out;
}

QVariantList MediaLogic::claimWarm(const QVariantList &requests)
{
    QList<WarmRequest> list;
    for (const QVariant &value : requests) {
        const QVariantMap map = value.toMap();
        list.push_back({map.value("method").toString(), map.value("url").toString()});
    }
    return requestList(m_warmed.claimAll(list));
}

QVariantList MediaLogic::outlineRings(double width, double height,
                                      const QVariantList &outlines, double radius) const
{
    QList<TileOutline> list;
    for (const QVariant &value : outlines) {
        const QVariantMap map = value.toMap();
        TileOutline outline{map.value("key").toString(), map.value("color").toString(), {}};
        if (map.contains("label") && !map.value("label").isNull())
            outline.label = map.value("label").toString();
        list.append(outline);
    }
    QVariantList out;
    for (const OutlineRing &ring : panbooru::core::outlineRings(width, height, list, radius)) {
        out.append(QVariantMap{
            {"key", ring.key},
            {"label", ring.label ? QVariant(*ring.label) : QVariant()},
            {"stroke", ring.stroke},
            {"colorPath", ring.colorPath},
            {"shadePath", ring.shadePath},
        });
    }
    return out;
}

QString MediaLogic::squirclePath(double width, double height, double radius) const
{
    return panbooru::core::squirclePath(width, height, radius);
}

QString MediaLogic::favoriteOutline(double width, double height) const
{
    return panbooru::core::favoriteOutline(width, height);
}

QString MediaLogic::selectionOutline(double width, double height, double stroke) const
{
    return panbooru::core::selectionOutline(width, height, stroke);
}

QVariantMap MediaLogic::morphTileGeometry(const QVariantMap &tile, const QVariantMap &display,
                                          double radius) const
{
    const MorphTileGeometry g =
        panbooru::core::morphTileGeometry(rectOf(tile), rectOf(display), radius);
    return {{"tx", g.tx},
            {"ty", g.ty},
            {"scale", g.scale},
            {"insetX", g.insetX},
            {"insetY", g.insetY},
            {"clipWidth", g.clipWidth},
            {"clipHeight", g.clipHeight},
            {"clipRadius", g.clipRadius}};
}

QVariantMap MediaLogic::flipTransform(const QVariantMap &from, const QVariantMap &to) const
{
    return transformMap(panbooru::core::flipTransform(rectOf(from), rectOf(to)));
}

QVariantMap MediaLogic::morphFromOrigin(const QVariantMap &origin, const QVariantMap &placed,
                                        const QVariantMap &size) const
{
    return transformMap(panbooru::core::morphFromOrigin(
        rectOf(origin), placed.value("left").toDouble(), placed.value("top").toDouble(),
        size.value("width").toDouble(), size.value("height").toDouble()));
}

double MediaLogic::galleryScrollDelta(double rowTop, double rowBottom, double viewTop,
                                      double viewBottom) const
{
    return panbooru::core::galleryScrollDelta(rowTop, rowBottom, viewTop, viewBottom);
}
