#pragma once

#include "backendaccess.h"

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>
#include <QQmlParserStatus>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

/// Search downloads (docs/features/search-downloads.md) from QML: the download sheet (count,
/// file name preview, folder) and starting a download, the task bar's actions on one and
/// revealing its folder. The list itself comes with `JobsModel.tasks` (`searchDownloads`), which
/// refreshes on `Backend::changed("downloads")`.
///
///   SearchDownloadsController { id: downloads; onStarted: view => ...; onStartFailed: m => ... }
///   downloads.preview(body, r => ...); downloads.start(body); downloads.act(id, "pause")
class SearchDownloadsController : public QObject,
                                  public panbooru::app::BackendClient,
                                  public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
public:
    explicit SearchDownloadsController(QObject *parent = nullptr);
    explicit SearchDownloadsController(panbooru::backend::Backend *backend,
                                       QObject *parent = nullptr);
    void classBegin() override {}
    /// Created by QML: works on the engine's backend unless one was set.
    void componentComplete() override;

    /// `callback({ok, total, existing, message})`: the booru's count for the frozen query and the
    /// posts the folder's `.panbooru.json` already lists.
    Q_INVOKABLE void preview(const QVariantMap &request, const QJSValue &callback);
    /// Creates a download (`SearchDownloadService::create` body); `started(view)` or
    /// `startFailed(message)`.
    Q_INVOKABLE void start(const QVariantMap &request);
    /// `{ok, error, names (up to 3), unique}` for Explore post maps, every tag counted as general.
    /// A post's `{id}` is its booru's own id (`remoteId`, else the id of its key).
    Q_INVOKABLE QVariantMap previewNames(const QString &templateText,
                                         const QVariantList &posts) const;
    /// The same with the tags' real categories, looked up on `booru` (the request's; empty for
    /// Gelbooru) with SourceService::lookupTagsOn; `callback(result)`.
    Q_INVOKABLE void previewNamesAsync(const QString &templateText, const QVariantList &posts,
                                       const QString &booru, const QJSValue &callback);
    /// The download body of an exploration view (`Workspace.viewById`): its query and filters,
    /// with the system time zone for posted bounds. A Multi-Booru view's says `multi`, and is
    /// refused by `preview` and `start`.
    Q_INVOKABLE QVariantMap viewRequest(const QVariantMap &view) const;
    /// `parent/<name made file-safe>` as a local path.
    Q_INVOKABLE QString folderFor(const QUrl &parent, const QString &name) const;
    /// The path with the home folder shown as `~`.
    Q_INVOKABLE QString displayFolder(const QString &path) const;

    /// Import of a Panbooru download folder (Albums page): `callback({ok, error, name, posts,
    /// existing, missingFiles})`.
    Q_INVOKABLE void previewImport(const QUrl &folder, const QJSValue &callback);
    /// `destination` is `favorites` or `album` (`albumName`, found or created by name).
    /// `callback({ok, imported, existing, originals, skipped, message})`.
    Q_INVOKABLE void importFolder(const QUrl &folder, const QString &destination,
                                  const QString &albumName, const QJSValue &callback);

    /// `action` is one of pause, resume, cancel, retry, retry-skipped, dismiss, show (= reveal).
    Q_INVOKABLE void act(const QString &id, const QString &action);
    /// Opens the download's folder in the file manager.
    Q_INVOKABLE void reveal(const QString &id);

signals:
    void started(const QVariantMap &view);
    void startFailed(const QString &message);
    void actionFailed(const QString &message);

private:
    QVariantMap names(const QString &templateText, const QVariantList &posts,
                      const QHash<QString, QString> &categories) const;
};
