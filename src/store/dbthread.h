#pragma once

#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QThread>
#include <functional>

namespace panbooru::store
{

/// Opens a SQLite connection (WAL, foreign keys on, busy timeout) under a unique connection name.
/// Used by DbThread, by tests, and by tools. Does not run migrations.
QSqlDatabase openConnection(const QString &path, const QString &connectionName, bool readOnly = false);

/// Owns the single write connection on its own thread. THE DB IS TOUCHED ONLY FROM THIS THREAD
/// (readers may open short-lived read connections via `openConnection(..., readOnly=true)` on
/// their own worker threads). The GUI thread never touches SQLite.
///
///   db.run([=](QSqlDatabase &conn) { ...queries...; }, this, [=] { ...back on caller thread... });
///   db.exec(job)  // fire and forget
class DbThread : public QObject
{
    Q_OBJECT
public:
    explicit DbThread(QObject *parent = nullptr);
    ~DbThread() override;

    /// Opens (creating) the database at `path` and migrates it. Blocks until done. `path` may be
    /// ":memory:" only for tests that stay on this thread. Returns false and sets `error` on failure.
    bool open(const QString &path, QString *error = nullptr);
    QString path() const { return m_path; }

    /// Runs `work` on the DB thread. Afterwards `done` runs on `context`'s thread (if given).
    void run(std::function<void(QSqlDatabase &)> work, QObject *context = nullptr,
             std::function<void()> done = {});

    /// Blocks the caller until `work` has run on the DB thread. For tests, shutdown and startup
    /// recovery only: never call from the GUI thread during normal operation.
    void runBlocking(std::function<void(QSqlDatabase &)> work);

    /// Stops the thread after pending work finishes and closes the connection.
    void close();

private:
    QThread m_thread;
    QObject *m_worker = nullptr; ///< Lives on m_thread; carries queued invocations.
    QString m_path;
    QString m_connection;
};

} // namespace panbooru::store
