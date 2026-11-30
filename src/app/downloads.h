#pragma once

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QUrl>

namespace panbooru::backend
{
class Download;
class Downloader;
} // namespace panbooru::backend

/// List model of downloads (newest first; finished ones stay until cleared) for the task bar and
/// popovers. Starting a download happens through `Api.download(...)` or `Api.exportItems(...)`;
/// this singleton is the live view of them.
///
///   ListView { model: Downloads; delegate: ... model.name, model.progress, model.state }
///   Downloads.cancel(id);  Downloads.reveal(id);  Downloads.clearFinished();
///
/// Roles: downloadId, name, path, state ("running" | "finished" | "failed" | "cancelled"),
/// progress (0..1, -1 when the size is unknown), received, total, errorText, errorCode, omitted.
class Downloads : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY activeCountChanged)
    /// Mean progress of running downloads, -1 when none are running or a size is unknown.
    Q_PROPERTY(double activeProgress READ activeProgress NOTIFY activeProgressChanged)
    /// Where new downloads go. Saved in QSettings ("panbooru-download-dir"); an empty value means
    /// the default. `PANBOORU_DOWNLOAD_DIR` overrides any saved folder (`directoryLocked`).
    Q_PROPERTY(QString directory READ directory WRITE setDirectory NOTIFY directoryChanged)
    Q_PROPERTY(QString defaultDirectory READ defaultDirectory CONSTANT)
    Q_PROPERTY(bool customDirectory READ customDirectory NOTIFY directoryChanged)
    Q_PROPERTY(bool directoryLocked READ directoryLocked CONSTANT)
public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        NameRole,
        PathRole,
        StateRole,
        ProgressRole,
        ReceivedRole,
        TotalRole,
        ErrorTextRole,
        ErrorCodeRole,
        OmittedRole,
    };
    Q_ENUM(Role)

    explicit Downloads(panbooru::backend::Downloader *downloader, QObject *parent = nullptr);
    static Downloads *create(QQmlEngine *engine, QJSEngine *);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int activeCount() const;
    double activeProgress() const;
    QString directory() const;
    void setDirectory(const QString &directory);
    QString defaultDirectory() const;
    bool customDirectory() const;
    bool directoryLocked() const;

    /// Applies the saved download folder to `downloader` (unless the environment overrides it).
    static void restoreDirectory(panbooru::backend::Downloader *downloader);

    /// Sets the download folder from a picked folder URL (or local path). Creates it if needed;
    /// returns false, changing nothing, when it is not a writable directory.
    Q_INVOKABLE bool chooseDirectory(const QUrl &folder);
    /// Back to the default folder.
    Q_INVOKABLE void resetDirectory();

    Q_INVOKABLE void cancel(double id);
    Q_INVOKABLE void cancelAll();
    /// Removes one finished/failed/cancelled entry from the list (the file stays).
    Q_INVOKABLE void remove(double id);
    Q_INVOKABLE void clearFinished();
    /// Shows the downloaded file in the file manager (opens the folder where it cannot select).
    Q_INVOKABLE void reveal(double id);
    /// Opens the downloaded file with the default application.
    Q_INVOKABLE void open(double id);

signals:
    void countChanged();
    void activeCountChanged();
    void activeProgressChanged();
    void directoryChanged();
    /// A download ended; `ok` is false for failures and cancellations.
    void downloadFinished(double id, bool ok, const QString &path, const QString &message);

private:
    int rowOf(quint64 id) const;
    void watch(panbooru::backend::Download *download);
    void touch();
    panbooru::backend::Downloader *m_downloader;
    QList<panbooru::backend::Download *> m_items; ///< newest first
    int m_lastActive = 0;
    double m_lastProgress = -2;
};
