#pragma once

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QStringList>
#include <QVariantMap>

#include "core/tagmeta.h"

/// Viewer helpers that need C++: the shared tag-metadata cache (POST /api/source/gelbooru/tags),
/// per-view panel preferences and an on-disk size probe.
///
///   ViewerSupport.tagMeta(names)      -> {name: {category, count}} for cached names
///   ViewerSupport.ensureTags(names)   fetches missing names; `tagsChanged()` fires when rows land
///   ViewerSupport.panelOpen(viewKey) / setPanelOpen(viewKey, open)   (default closed)
///   ViewerSupport.panelWidth(viewKey) / setPanelWidth(viewKey, px)   (default 310)
///   ViewerSupport.probeSize(path, cb)  size of the original once on disk (saved or downloaded
///                                      for viewing); cb(bytes) or cb(-1). No network.
class ViewerSupport : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit ViewerSupport(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QVariantMap tagMeta(const QStringList &names) const;
    Q_INVOKABLE void ensureTags(const QStringList &names);
    Q_INVOKABLE bool panelOpen(const QString &viewKey) const;
    Q_INVOKABLE void setPanelOpen(const QString &viewKey, bool open);
    Q_INVOKABLE int panelWidth(const QString &viewKey) const;
    Q_INVOKABLE void setPanelWidth(const QString &viewKey, int width);
    Q_INVOKABLE void probeSize(const QString &path, const QJSValue &callback);
    /// Downloads `path` (an original) into the cache directory and calls cb(fileUrl) (or cb("")).
    /// Used for animated GIF/WebP, which AnimatedImage can only read from a URL or file.
    Q_INVOKABLE void fetchToFile(const QString &path, const QJSValue &callback);
    /// Issues cache-warming requests ([{method, url}], see MediaLogic.claimWarm); bodies are
    /// dropped.
    Q_INVOKABLE void warm(const QVariantList &requests);

signals:
    void tagsChanged();

private:
    panbooru::core::TagMetaCache m_cache;
};
