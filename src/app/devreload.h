#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QQmlAbstractUrlInterceptor>
#include <QQmlError>
#include <QString>
#include <QTimer>

class QQmlEngine;

/// Dev-only live QML (debug builds; see `tools/dev/reload`).
///
/// - Live QML: `qrc:/qt/qml/Panbooru/...` documents (and icons) load from the source tree, so a
///   QML edit needs no rebuild. On by default in debug builds; `PANBOORU_QML_LIVE=0` turns it off,
///   `PANBOORU_QML_LIVE=watch` also reloads on every QML save (debounced).
/// - Command channel: the app watches `<build>/dev-reload/`. A `command` file holding
///   `reload <id>` or `quit <id>` asks for a fresh QML engine or a clean exit; the app answers in
///   `status` as `<id> ok` or `<id> error` followed by the QML errors. The startup load answers
///   with the id `launch`. `instance` records this process's pid, PANBOORU_* environment
///   (secrets left out) and arguments so the script can find and restart it.
///
/// Backend, database thread and process singletons (Workspace, ApiBridge) live on across a
/// reload; per-engine QML singletons and all QML state start over.
class DevReloader : public QObject
{
    Q_OBJECT

public:
    explicit DevReloader(QObject *parent = nullptr);
    ~DevReloader() override;

    /// True when the binary is a debug build and live QML is not switched off.
    bool enabled() const { return m_enabled; }

    /// Points `engine` at the source tree and collects its warnings for the next status.
    void attach(QQmlEngine *engine);
    /// Writes the outcome of the load that answered `id` to the status file.
    void report(const QString &id, bool ok);

signals:
    void reloadRequested(const QString &id);
    void quitRequested(const QString &id);

private:
    /// Pid of another live process that owns the reload channel, else 0.
    qint64 channelHolder() const;
    class SourceInterceptor : public QQmlAbstractUrlInterceptor
    {
    public:
        QString root;
        QUrl intercept(const QUrl &url, DataType type) override;
    };

    void writeInstance();
    void readCommand();
    void watchSources();

    bool m_enabled = false;
    bool m_ownsChannel = false; ///< This process answers tools/dev/reload.
    QString m_dir;
    QString m_lastId;
    QList<QQmlError> m_errors;
    SourceInterceptor m_interceptor;
    QFileSystemWatcher m_commandWatcher;
    QFileSystemWatcher m_sourceWatcher;
    QTimer m_debounce;
};
