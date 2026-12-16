#include "dbthread.h"

#include "migrations.h"

#include <QMetaObject>
#include <QPointer>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QDir>
#include <QFileInfo>

namespace panbooru::store
{

QSqlDatabase openConnection(const QString &path, const QString &connectionName, bool readOnly)
{
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    db.setDatabaseName(path);
    QStringList opts{QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000")};
    if (readOnly)
        opts << QStringLiteral("QSQLITE_OPEN_READONLY");
    db.setConnectOptions(opts.join(QLatin1Char(';')));
    if (!db.open())
        return db;
    QSqlQuery q(db);
    q.exec(QStringLiteral("pragma foreign_keys = on"));
    // Map the file instead of copying pages through read(), keep more pages cached, and build
    // sort and group temporaries in memory.
    q.exec(QStringLiteral("pragma mmap_size = 268435456"));
    q.exec(QStringLiteral("pragma cache_size = -32000"));
    q.exec(QStringLiteral("pragma temp_store = memory"));
    if (!readOnly) {
        q.exec(QStringLiteral("pragma journal_mode = wal"));
        q.exec(QStringLiteral("pragma synchronous = normal"));
    }
    return db;
}

DbThread::DbThread(QObject *parent) : QObject(parent)
{
    m_thread.setObjectName(QStringLiteral("panbooru-db"));
    m_worker = new QObject;
    m_worker->moveToThread(&m_thread);
    m_thread.start();
    m_readThread.setObjectName(QStringLiteral("panbooru-db-read"));
    m_readWorker = new QObject;
    m_readWorker->moveToThread(&m_readThread);
    m_readThread.start();
}

DbThread::~DbThread()
{
    close();
    delete m_worker; // threads stopped; safe
    delete m_readWorker;
}

bool DbThread::open(const QString &path, QString *error)
{
    m_path = path;
    m_connection = QStringLiteral("panbooru-write-") + QUuid::createUuid().toString(QUuid::Id128);
    m_readConnection = QStringLiteral("panbooru-read-") + QUuid::createUuid().toString(QUuid::Id128);
    if (path != QLatin1String(":memory:"))
        QDir().mkpath(QFileInfo(path).absolutePath());
    bool ok = false;
    QString err;
    runBlocking([&](QSqlDatabase &) {
        QSqlDatabase db = openConnection(path, m_connection);
        if (!db.isOpen()) {
            err = db.lastError().text();
            return;
        }
        // A library that is upgraded keeps a copy of itself from before, next to it.
        ok = migrate(db, &err,
                     path == QLatin1String(":memory:") ? QString() : QFileInfo(path).absolutePath());
    });
    if (!ok && error)
        *error = err;
    return ok;
}

void DbThread::run(std::function<void(QSqlDatabase &)> work, QObject *context,
                   std::function<void()> done)
{
    const QString conn = m_connection;
    QMetaObject::invokeMethod(
        m_worker,
        [work = std::move(work), conn, context = QPointer<QObject>(context),
         done = std::move(done)]() {
            QSqlDatabase db = QSqlDatabase::database(conn, false);
            work(db);
            if (done && context)
                QMetaObject::invokeMethod(context, done, Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}

void DbThread::read(std::function<void(QSqlDatabase &)> work, QObject *context,
                    std::function<void()> done)
{
    if (m_path == QLatin1String(":memory:") || m_readConnection.isEmpty()) {
        run(std::move(work), context, std::move(done));
        return;
    }
    const QString conn = m_readConnection;
    const QString path = m_path;
    QMetaObject::invokeMethod(
        m_readWorker,
        [work = std::move(work), conn, path, context = QPointer<QObject>(context),
         done = std::move(done)]() {
            QSqlDatabase db = QSqlDatabase::contains(conn) ? QSqlDatabase::database(conn, false)
                                                           : openConnection(path, conn, true);
            work(db);
            if (done && context)
                QMetaObject::invokeMethod(context, done, Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}

void DbThread::runBlocking(std::function<void(QSqlDatabase &)> work)
{
    const QString conn = m_connection;
    QMetaObject::invokeMethod(
        m_worker,
        [&]() {
            QSqlDatabase db = conn.isEmpty() ? QSqlDatabase() : QSqlDatabase::database(conn, false);
            work(db);
        },
        Qt::BlockingQueuedConnection);
}

void DbThread::close()
{
    if (m_readThread.isRunning()) {
        const QString conn = m_readConnection;
        QMetaObject::invokeMethod(
            m_readWorker,
            [conn]() {
                if (conn.isEmpty() || !QSqlDatabase::contains(conn))
                    return;
                {
                    QSqlDatabase db = QSqlDatabase::database(conn, false);
                    if (db.isOpen())
                        db.close();
                }
                QSqlDatabase::removeDatabase(conn);
            },
            Qt::BlockingQueuedConnection);
        m_readThread.quit();
        m_readThread.wait();
    }
    if (!m_thread.isRunning())
        return;
    if (!m_connection.isEmpty()) {
        const QString conn = m_connection;
        QMetaObject::invokeMethod(
            m_worker,
            [conn]() {
                {
                    QSqlDatabase db = QSqlDatabase::database(conn, false);
                    if (db.isOpen()) {
                        // Refresh query planner statistics where they have drifted (cheap).
                        QSqlQuery(db).exec(QStringLiteral("pragma optimize"));
                        db.close();
                    }
                }
                QSqlDatabase::removeDatabase(conn);
            },
            Qt::BlockingQueuedConnection);
    }
    m_thread.quit();
    m_thread.wait();
}

} // namespace panbooru::store
