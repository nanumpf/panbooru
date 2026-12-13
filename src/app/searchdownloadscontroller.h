#pragma once

#include "backendaccess.h"

#include <QObject>
#include <QQmlEngine>
#include <QQmlParserStatus>

/// Search downloads (docs/features/search-downloads.md) from QML: the task bar's actions on a
/// download and revealing its folder. The list itself comes with `JobsModel.tasks`
/// (`searchDownloads`), which refreshes on `Backend::changed("downloads")`.
///
///   SearchDownloadsController { id: downloads; onActionFailed: message => ... }
///   downloads.act(id, "pause"); downloads.reveal(id)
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

    /// `action` is one of pause, resume, cancel, retry, retry-skipped, dismiss, show (= reveal).
    Q_INVOKABLE void act(const QString &id, const QString &action);
    /// Opens the download's folder in the file manager.
    Q_INVOKABLE void reveal(const QString &id);

signals:
    void actionFailed(const QString &message);
};
