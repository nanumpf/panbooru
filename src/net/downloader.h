#pragma once

#include <QByteArray>
#include <QFile>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

class QNetworkReply;

namespace panbooru::net
{

class ApiClient;

/// One streamed download. Bytes go straight from the socket to `<target>.part`; nothing is held in
/// memory beyond the network read buffer. On success the part file is renamed to a unique name.
class Download : public QObject
{
    Q_OBJECT
public:
    enum class State { Running, Finished, Failed, Cancelled };
    Q_ENUM(State)

    quint64 id() const { return m_id; }
    State state() const { return m_state; }
    bool isActive() const { return m_state == State::Running; }
    /// Name shown to the user: the final file name once known, else the suggested one.
    QString name() const { return m_name; }
    /// Final path once finished; the part file while running.
    QString path() const { return m_path; }
    qint64 received() const { return m_received; }
    /// -1 when the server did not announce a length.
    qint64 total() const { return m_total; }
    /// 0..1, or -1 when the total is unknown.
    double progress() const;
    QString error() const { return m_error; }
    QString errorCode() const { return m_errorCode; }
    int httpStatus() const { return m_httpStatus; }
    /// Exports: items the server left out (`X-Panbooru-Export-Omitted`); -1 when not an export.
    int omitted() const { return m_omitted; }
    int included() const { return m_included; }

    void cancel();

signals:
    /// Any change a view cares about (progress, state, name).
    void changed();
    void finished(bool ok);

private:
    friend class Downloader;
    explicit Download(quint64 id, QObject *parent) : QObject(parent), m_id(id) {}

    quint64 m_id;
    State m_state = State::Running;
    QString m_name;
    QString m_path;
    QString m_error;
    QString m_errorCode;
    qint64 m_received = 0;
    qint64 m_total = -1;
    int m_httpStatus = 0;
    int m_omitted = -1;
    int m_included = -1;
    QPointer<QNetworkReply> m_reply;
    QFile m_file;
    QString m_directory;
    QString m_suggested;
    bool m_headersSeen = false;
    bool m_cancelRequested = false;
};

/// Starts downloads through the ApiClient's network manager (session cookie, no Origin).
///
///   dl = downloader.get("/api/media/<ref>?download=1", "original");
///   dl = downloader.exportItems({{"itemIds", ids}});   // POST /api/library/exports -> ZIP
///
/// `POST /api/library/exports` answers with the ZIP itself (verified against the server: no job,
/// no polling), so an export is simply a streamed POST.
class Downloader : public QObject
{
    Q_OBJECT
public:
    explicit Downloader(ApiClient *client, QObject *parent = nullptr);

    /// Target directory. Defaults to the user's Downloads folder; `PANBOORU_DOWNLOAD_DIR`
    /// overrides it (tests, CI).
    QString directory() const { return m_directory; }
    void setDirectory(const QString &directory) { m_directory = directory; }

    /// Only `/api/media/` and `/api/library/originals/` paths are accepted (null otherwise).
    Download *get(const QString &pathAndQuery, const QString &suggestedName);
    /// POST /api/library/exports with `body` (`{itemIds}` or a query descriptor).
    Download *exportItems(const QJsonValue &body,
                          const QString &suggestedName = QStringLiteral("panbooru.zip"));
    /// Generic streamed request (tests).
    Download *start(const QByteArray &method, const QString &pathAndQuery, const QJsonValue &body,
                    const QString &suggestedName);

    QList<Download *> downloads() const { return m_downloads; }
    Download *find(quint64 id) const;
    /// Forgets finished, failed and cancelled downloads (files stay on disk).
    void clearFinished();
    void remove(quint64 id);

    /// File name from a Content-Disposition header value, sanitized to a bare file name.
    static QString fileNameFromDisposition(const QByteArray &header);
    /// Strips directories, control characters and leading dots; empty when nothing usable remains.
    static QString sanitizeFileName(const QString &name);
    /// `name`, `name (1).ext`, ... — first that does not exist in `directory`.
    static QString uniquePath(const QString &directory, const QString &fileName);

signals:
    void downloadAdded(panbooru::net::Download *download);
    void downloadRemoved(quint64 id);

private:
    void onReadyRead(Download *d);
    void onFinished(Download *d);
    void fail(Download *d, const QString &code, const QString &message);
    ApiClient *m_client;
    QString m_directory;
    QList<Download *> m_downloads;
    quint64 m_nextId = 1;
};

} // namespace panbooru::net
