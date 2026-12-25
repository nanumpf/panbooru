#pragma once

#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

namespace panbooru::backend
{
class Backend;
}

namespace panbooru::backend
{

/// One user download into the Downloads folder: an original copied from the library (or, for an
/// unsaved post, fetched through the backend's policy-checked fetcher first), or a ZIP export.
/// Bytes go to `<target>.part` and are renamed to a unique name on success.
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
    /// Final path once finished.
    QString path() const { return m_path; }
    qint64 received() const { return m_received; }
    /// -1 when unknown.
    qint64 total() const { return m_total; }
    /// 0..1, or -1 when the total is unknown.
    double progress() const;
    QString error() const { return m_error; }
    /// Failure code: NOT_FOUND, POLICY_REJECTED, NETWORK, IO, CANCELLED, or an export's
    /// (BAD_REQUEST, PAYLOAD_TOO_LARGE, ...). Empty when none.
    QString errorCode() const { return m_errorCode; }
    /// Exports: items left out because they have no stored original; -1 when not an export.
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
    /// Stops the work still writing for this download (an export worker at quit).
    ~Download() override { m_abort->store(true); }
    void settle(State state, const QString &code = {}, const QString &message = {});

    quint64 m_id;
    State m_state = State::Running;
    QString m_name;
    QString m_path;
    QString m_error;
    QString m_errorCode;
    qint64 m_received = 0;
    qint64 m_total = -1;
    int m_omitted = -1;
    int m_included = -1;
    QString m_directory;
    QString m_suggested;
    quint64 m_request = 0; ///< pending DerivativeService request, if any
    std::function<void()> m_onCancel;
    std::shared_ptr<std::atomic_bool> m_abort = std::make_shared<std::atomic_bool>(false);
};

/// Starts downloads in-process:
///
///   dl = downloader.get("/api/library/originals/<itemId>?download=1", "name");
///   dl = downloader.get("/api/media/<ref>?download=1", "name");   // unsaved post: fetched first
///   dl = downloader.exportItems({{"itemIds", ids}});              // ZIP of stored originals
///
/// Paths keep the legacy shape so QML call sites did not change; nothing touches HTTP: `get` asks
/// DerivativeService for the file, `exportItems` runs ExportService.
class Downloader : public QObject
{
    Q_OBJECT
public:
    explicit Downloader(panbooru::backend::Backend *backend, QObject *parent = nullptr);

    /// Target directory. Defaults to the user's Downloads folder; `PANBOORU_DOWNLOAD_DIR`
    /// overrides it (tests, CI).
    QString directory() const { return m_directory; }
    void setDirectory(const QString &directory) { m_directory = directory; }
    /// `PANBOORU_DOWNLOAD_DIR`, else the user's Downloads folder, else home.
    static QString defaultDirectory();
    /// True when `PANBOORU_DOWNLOAD_DIR` is set; it then wins over a saved folder.
    static bool directoryOverridden();

    /// Only `/api/media/` and `/api/library/originals/` paths are accepted (null otherwise).
    Download *get(const QString &pathAndQuery, const QString &suggestedName);
    /// Export of `{itemIds}` (optionally `archive: true`) or a favorites/album descriptor.
    Download *exportItems(const QJsonValue &body,
                          const QString &suggestedName = QStringLiteral("panbooru.zip"));

    QList<Download *> downloads() const { return m_downloads; }
    Download *find(quint64 id) const;
    /// Forgets finished, failed and cancelled downloads (files stay on disk).
    void clearFinished();
    /// Forgets every download, running ones too (safe-mode switch: their names name posts).
    /// Running ones finish (or fail) without signalling anyone and are deleted once settled;
    /// they can no longer be cancelled. Every workspace switch passes through safe mode (closing
    /// fails closed), so this runs on any switch, not only on a change between the two modes.
    void forgetAll();
    void remove(quint64 id);

    /// File name from a Content-Disposition header value, sanitized to a bare file name.
    static QString fileNameFromDisposition(const QByteArray &header);
    /// Strips directories, control characters and leading dots; empty when nothing usable remains.
    static QString sanitizeFileName(const QString &name);
    /// `name`, `name (1).ext`, ... — first that does not exist in `directory`.
    /// Also not one that `taken` (optional) returns true for.
    static QString uniquePath(const QString &directory, const QString &fileName,
                              const std::function<bool(const QString &path)> &taken = {});

signals:
    void downloadAdded(panbooru::backend::Download *download);
    void downloadRemoved(quint64 id);

private:
    struct Targets;
    /// `uniquePath` that no other running download or export writes to. The path is this one's
    /// until the last copy of `hold` is gone. Any thread.
    static QString claimPath(const std::shared_ptr<Targets> &targets, const QString &directory,
                             const QString &fileName, std::shared_ptr<void> *hold);
    Download *create(const QString &suggestedName);
    void copyFile(Download *d, const QString &source);
    panbooru::backend::Backend *m_backend;
    QString m_directory;
    std::shared_ptr<Targets> m_targets; ///< shared: a copy may outlive this object
    QList<Download *> m_downloads;
    quint64 m_nextId = 1;
};

} // namespace panbooru::backend
