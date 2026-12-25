#include "backupcontroller.h"
#include "appcontext.h"

#include "backendaccess.h"

#include <QCoreApplication>
#include <QDir>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QThreadPool>
#include <optional>

using namespace panbooru;
using backend::jobs::BackupResult;
using backend::jobs::BackupService;

namespace
{
std::optional<BackupResult> s_startupRestore;

QVariantMap infoOf(const BackupResult &r)
{
    return {{QStringLiteral("folder"), r.folder},
            {QStringLiteral("originals"), r.originals},
            {QStringLiteral("bytes"), double(r.bytes)},
            {QStringLiteral("createdAt"), double(r.createdAt)},
            {QStringLiteral("schemaVersion"), r.schemaVersion}};
}
} // namespace

BackupController::BackupController(QObject *parent) : QObject(parent)
{}

BackupController::BackupController(panbooru::backend::Backend *backend, QObject *parent) : BackupController(parent)
{
    setBackend(backend);
}

void BackupController::componentComplete()
{
    if (!appBackend())
        setBackend(panbooru::app::AppContext::backendOf(this));
}

void BackupController::backendChanged()
{
    if (auto *svc = service<BackupService>()) {
        connect(svc, &BackupService::progress, this, [this](int done, int total) {
            m_copied = done;
            m_total = total;
            emit stateChanged();
        });
        if (svc->running()) { // started from another page instance, whose callback went with it
            m_phase = QStringLiteral("backup");
            connect(svc, &BackupService::finished, this, &BackupController::ended,
                    Qt::SingleShotConnection);
        }
    }
}

void BackupController::setStartupRestore(const BackupResult &result)
{
    s_startupRestore = result;
}

QVariantMap BackupController::lastRestore() const
{
    if (!s_startupRestore)
        return {};
    QVariantMap out = infoOf(*s_startupRestore);
    out.insert(QStringLiteral("ok"), s_startupRestore->ok);
    out.insert(QStringLiteral("error"), s_startupRestore->error);
    out.insert(QStringLiteral("replaced"), s_startupRestore->replaced);
    return out;
}

QString BackupController::defaultFolder() const
{
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return docs.isEmpty() ? QDir::homePath() : docs;
}

void BackupController::setPhase(const QString &phase)
{
    m_phase = phase;
    emit stateChanged();
}

void BackupController::backup(const QUrl &folder)
{
    auto *svc = service<BackupService>();
    if (busy() || !svc)
        return;
    const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    m_copied = 0;
    m_total = 0;
    setPhase(QStringLiteral("backup"));
    svc->backup(path, this, [this](const BackupResult &r) { ended(r); });
}

void BackupController::ended(const BackupResult &r)
{
    setPhase({});
    if (!r.ok) {
        emit failed(r.error);
        return;
    }
    m_lastBackup = r.folder;
    emit stateChanged();
    emit backedUp(r.folder, r.originals, double(r.bytes));
}

void BackupController::inspect(const QUrl &folder)
{
    if (busy())
        return;
    const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    setPhase(QStringLiteral("inspect"));
    QPointer<BackupController> self(this);
    // quick_check reads the whole backup database: not on the GUI thread.
    QThreadPool::globalInstance()->start([self, path] {
        const BackupResult r = backend::jobs::inspectBackup(path);
        QMetaObject::invokeMethod(
            qApp,
            [self, r] {
                if (!self)
                    return;
                self->setPhase({});
                if (r.ok)
                    emit self->inspected(infoOf(r));
                else
                    emit self->failed(r.error);
            },
            Qt::QueuedConnection);
    });
}

void BackupController::restore(const QUrl &folder)
{
    backend::Backend *b = appBackend();
    if (busy() || !b)
        return;
    const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    const backend::DataPaths paths = b->paths();
    setPhase(QStringLiteral("restore"));
    QPointer<BackupController> self(this);
    QThreadPool::globalInstance()->start([self, path, paths] {
        const BackupResult r = backend::jobs::scheduleRestore(path, paths);
        QMetaObject::invokeMethod(
            qApp,
            [self, r] {
                if (!self)
                    return;
                if (!r.ok) {
                    self->setPhase({});
                    emit self->failed(r.error);
                    return;
                }
                emit self->restoreScheduled(); // the phase stays "restore" until the restart
            },
            Qt::QueuedConnection);
    });
}

void BackupController::restartNow()
{
    // The new process waits for this one's library lock (main.cpp) and then restores.
    QStringList args = QCoreApplication::arguments();
    args.removeFirst();
    if (QProcess::startDetached(QCoreApplication::applicationFilePath(), args))
        QCoreApplication::quit();
    else
        emit failed(tr("Panbooru could not restart itself. Quit and open it again to finish the restore."));
}
