#pragma once

#include "backendaccess.h"

class ApiBridge;

#include <QHash>
#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

#include "core/tagmeta.h"

/// Viewer helpers that need C++: the shared tag-metadata cache (SourceService::tagsOn, one cache
/// per booru), per-view panel preferences and an on-disk size probe.
///
///   ViewerSupport.actId(post)         the key of the copy that actions on a post use (saving, albums,
///                                     notes, tags, links, downloads): its `actId` (a Multi-Booru
///                                     tile whose better copy came later, multifeed.h), else its
///                                     `id`. Identity (selection, progress, the open post, scroll
///                                     anchors) stays `post.id`
///   ViewerSupport.actIds(posts)       `actId` of each, without copying the posts
///   ViewerSupport.tagMeta(names, postKey)    -> {name: {category, count}} for cached names
///   ViewerSupport.ensureTags(names, postKey[, ahead]) fetches missing names; `tagsChanged()`
///                                            fires when rows land. On a booru whose posts tell
///                                            their tags (rule34.xxx) one request asks for the
///                                            post's; `ahead` (a neighbour warmed) waits behind
///                                            the posts asked for without it
///       `postKey`: the post's key (`remoteId` of a library post, else its `id`); its booru is
///       asked. Without one, or for a source that is no booru (a foreign archive's), Gelbooru.
///       `count` is null when the booru doesn't know it.
///   ViewerSupport.panelOpen(viewKey) / setPanelOpen(viewKey, open)   (default closed)
///   ViewerSupport.panelWidth(viewKey) / setPanelWidth(viewKey, px)   (default 310)
///   ViewerSupport.notes(post, cb)     cb(notes) for the notes of the post's acted copy, [] on failure
///   ViewerSupport.probeSize(path, cb)  size of the original once on disk (saved or downloaded
///                                      for viewing); cb(bytes) or cb(-1). No network.
class ViewerSupport : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit ViewerSupport(QObject *parent) : QObject(parent) {}
    explicit ViewerSupport(panbooru::backend::Backend *backend, QObject *parent = nullptr)
        : ViewerSupport(parent)
    {
        setBackend(backend);
    }
    /// The engine's backend (AppContext).
    static ViewerSupport *create(QQmlEngine *engine, QJSEngine *);

    Q_INVOKABLE QString actId(const QVariantMap &post) const;
    Q_INVOKABLE QStringList actIds(const QJSValue &posts) const;
    Q_INVOKABLE QVariantMap tagMeta(const QStringList &names, const QString &postKey = {}) const;
    Q_INVOKABLE void ensureTags(const QStringList &names, const QString &postKey = {},
                                bool ahead = false);
    /// The system asks for reduced motion (reducedmotion.h): the open/close flight is skipped.
    Q_INVOKABLE bool reducedMotion() const;
    Q_INVOKABLE bool panelOpen(const QString &viewKey) const;
    Q_INVOKABLE void setPanelOpen(const QString &viewKey, bool open);
    Q_INVOKABLE int panelWidth(const QString &viewKey) const;
    Q_INVOKABLE void setPanelWidth(const QString &viewKey, int width);
    Q_INVOKABLE void probeSize(const QString &path, const QJSValue &callback);
    /// Gelbooru notes of a viewer post (NotesService): cb([{id, x, y, width, height, body}]),
    /// cb([]) on any failure.
    Q_INVOKABLE void notes(const QVariantMap &post, const QJSValue &callback);
    /// Downloads `path` (an original) into the cache directory and calls cb(fileUrl) (or cb("")).
    /// Used for animated GIF/WebP, which AnimatedImage can only read from a URL or file.
    Q_INVOKABLE void fetchToFile(const QString &path, const QJSValue &callback);
    /// Preloads one neighbor ([{method, url}] from MediaLogic.neighborWarmPlan). A still post
    /// (`stillPath`, the path ViewerStage loads first) is downloaded and, when `decode`, decoded
    /// at the size the stage will request for a `width` x `height` post on a window of device
    /// pixel ratio `dpr`, so stepping to it shows at once. Video and animated posts (empty
    /// `stillPath`) only have their file fetched.
    Q_INVOKABLE void warm(const QVariantList &requests, const QString &stillPath, double width,
                          double height, bool decode, double dpr);

signals:
    void tagsChanged();

protected:
    void backendChanged() override;

private:
    /// Looks up `batches` of names on `booru` (planned by its cache) and writes the answers.
    void fetchTags(const QString &booru, const QList<QStringList> &batches);
    /// The booru whose tags a post shows (see `ensureTags`).
    static QString tagBooru(const QString &postKey);
    QHash<QString, panbooru::core::TagMetaCache> m_caches; ///< by booru
    ApiBridge *m_bridge = nullptr; ///< For resolving files; set by create.
    QSet<QString> m_fetched; ///< Media refs `warm` already fetched (video/animated originals).
};
