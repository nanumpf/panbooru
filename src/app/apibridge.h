#pragma once

#include <QJSValue>
#include <QObject>
#include <QHash>
#include <QQmlEngine>
#include <QUrl>

#include "backend/backend.h"
#include "backend/downloader.h"

/// `/api/media/<ref>` or `/api/library/originals/<id>` (query ignored) -> MediaRef string;
/// empty when the path is neither.
QString mediaRefForPath(const QString &path);

/// Puts `source` in `dir` as `<name>.<source suffix>` (a hard link, else a copy), replacing a file
/// of that name, so a drop target such as a chat app sees a readable file name. `name` is reduced
/// to letters, digits, '.', '-' and '_'. Returns the new path, "" on failure. Blocking I/O.
QString linkSharedFile(const QString &source, const QString &dir, const QString &name);

/// QML face of the in-process backend media and downloads, available as the `Api` singleton in the Panbooru module.
///
///
/// Paths are server-relative. Images go through `Api.image(path)`, which yields an
/// `image://api/...` URL served in-process by MediaImageProvider.
class ApiBridge : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Api)
    QML_SINGLETON
public:
    explicit ApiBridge(panbooru::backend::Backend *backend, QObject *parent = nullptr);

    /// The bridge of the engine's AppContext.
    static ApiBridge *create(QQmlEngine *engine, QJSEngine *);

    panbooru::backend::Backend *backend() const { return m_backend; }

    /// `image://api/<path without /api/>` for media and original derivatives, e.g.
    /// `Api.image("/api/media/" + ref + "?recipe=thumb")`.
    Q_INVOKABLE QString image(const QString &path) const;

    /// Percent-encodes one path segment or query value (encodeURIComponent).
    Q_INVOKABLE QString encode(const QString &value) const;

    /// `file://` URL of the media behind `/api/media/<ref>` or `/api/library/originals/<id>` if
    /// it was resolved before (see `resolveFile`); an invalid URL otherwise.
    Q_INVOKABLE QUrl streamUrl(const QString &path);
    /// Resolves the media behind `path` to a local file URL for QMediaPlayer / AnimatedImage:
    /// the stored original for saved items, else the remote file downloaded (through the
    /// backend's policy-checked fetcher) into the cache. Async: `callback(fileUrl)` gets "" on
    /// failure. QML never sees the path itself, only the opaque file URL.
    ///   Api.resolveFile("/api/library/originals/" + id, function (url) { player.source = url; })
    Q_INVOKABLE void resolveFile(const QString &path, const QJSValue &callback);
    void resolveFile(const QString &path, std::function<void(const QString &)> callback);
    /// Opens the video behind `path` for playback. `onUrl(url)` runs once with something to play:
    /// the local file URL when it is on disk, else, as soon as the first bytes are there, a
    /// loopback URL that plays it while it downloads (`MediaStreamServer`); "" on failure.
    /// `onEnd(ok)` runs once when the file is complete on disk or the download has failed (also
    /// after `onUrl`). Returns a handle for `closeStream`, 0 when neither will run later.
    Q_INVOKABLE double openStream(const QString &path, const QJSValue &onUrl, const QJSValue &onEnd);
    quint64 openStream(const QString &path, std::function<void(const QString &)> onUrl,
                       std::function<void(bool)> onEnd);
    /// Nobody watches any more: stops the download unless others wait for it (what arrived is kept
    /// for coming back). No callback runs after this.
    Q_INVOKABLE void closeStream(double handle);

    /// Original files of posts for a drag out of the app (e.g. into a chat): `items` are
    /// `{path, name}` with `path` as for `resolveFile` and `name` the file name without
    /// extension. Never waits for the network: `callback({urls, missing})` gets `file://` URLs of
    /// the originals already on disk, each under its readable name, and how many are not on disk
    /// yet; those start downloading into the cache so a later drag has them. More than
    /// `kMaxSharedFiles` items get no files at all.
    ///   Api.shareFiles([{ path: "/api/media/" + ref, name: "12345" }], r => ...)
    Q_INVOKABLE void shareFiles(const QVariantList &items, const QJSValue &callback);
    static constexpr int kMaxSharedFiles = 10;

    /// Streams `GET path` (e.g. `/api/media/<ref>?download=1`,
    /// `/api/library/originals/<id>?download=1`) into the Downloads folder. Returns the download id
    /// (0 when the path is not allowed). `callback({ok, path, name, message, code, omitted, cancelled})` runs once
    /// when it ends; progress lives in the `Downloads` model. Cancel with `Downloads.cancel(id)`.
    Q_INVOKABLE double download(const QString &path, const QString &suggestedName,
                                const QJSValue &callback = QJSValue());
    /// Exports `body` ({itemIds: [...]} or a query descriptor) as a ZIP into Downloads
    /// (ExportService::run). Same callback as `download`; `omitted` counts items without a stored
    /// original, `code` is PAYLOAD_TOO_LARGE for a selection over the limits.
    Q_INVOKABLE double exportItems(const QJSValue &body,
                                   const QString &suggestedName = QStringLiteral("panbooru.zip"),
                                   const QJSValue &callback = QJSValue());

    panbooru::backend::Downloader *downloader();

private:
    double finishWith(panbooru::backend::Download *download, const QJSValue &callback);
    void finishShare(quint64 id, const QStringList &urls, int missing);
    panbooru::backend::Backend *m_backend;
    panbooru::backend::Downloader *m_downloader = nullptr;
    QHash<QString, QUrl> m_resolved;
    QHash<quint64, quint64> m_streams; ///< open stream -> its request
    quint64 m_streamSeq = 0;
    QHash<quint64, QJSValue> m_shareCallbacks;
    quint64 m_shareSeq = 0;
    bool m_sharedCleared = false; ///< the share folder of an earlier run was emptied
};
