#include "backup.h"

#include "store/dbthread.h"
#include "store/migrations.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <memory>

namespace panbooru::backend::jobs
{
namespace
{
BackupResult failure(const QString &message)
{
    BackupResult r;
    r.error = message;
    return r;
}

QString sqlQuote(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

struct FileCopy {
    QString relative;
    qint64 size = 0;
};

QList<FileCopy> listFiles(const QString &root)
{
    QList<FileCopy> out;
    const QDir base(root);
    QDirIterator it(root, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        out.push_back({base.relativeFilePath(it.filePath()), it.fileInfo().size()});
    }
    return out;
}

/// Copies one file next to its final name, then renames: a crash never leaves a short file under
/// the real name. A file that is already there with the same size is kept.
bool copyFile(const QString &from, const QString &to, qint64 size, QString *error)
{
    if (QFileInfo::exists(to) && QFileInfo(to).size() == size)
        return true;
    QDir().mkpath(QFileInfo(to).absolutePath());
    const QString part = to + QStringLiteral(".part");
    QFile::remove(part);
    if (!QFile::copy(from, part)) {
        *error = QStringLiteral("Could not copy %1").arg(QFileInfo(from).fileName());
        return false;
    }
    if (QFileInfo(part).size() != size) {
        QFile::remove(part);
        *error = QStringLiteral("%1 changed while it was copied").arg(QFileInfo(from).fileName());
        return false;
    }
    QFile::remove(to);
    if (!QFile::rename(part, to)) {
        *error = QStringLiteral("Could not store %1").arg(QFileInfo(to).fileName());
        return false;
    }
    return true;
}

/// Runs `work` on a short-lived connection to `path`.
template <class Fn> bool withConnection(const QString &path, bool readOnly, Fn work)
{
    const QString name = QStringLiteral("panbooru-backup-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool ok = false;
    {
        QSqlDatabase db = store::openConnection(path, name, readOnly);
        if (db.isOpen())
            ok = work(db);
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
    return ok;
}

int schemaVersionOf(QSqlDatabase &db)
{
    QSqlQuery q(db);
    if (q.exec(QStringLiteral("select coalesce(max(version), 0) from schema_migrations")) && q.next())
        return q.value(0).toInt();
    return -1;
}
} // namespace

BackupService::BackupService(Backend &backend) : Service(backend)
{
    m_pool.setMaxThreadCount(1);
}

BackupService::~BackupService()
{
    m_cancel = true;
    m_pool.waitForDone();
    // The app quit during a backup, whose end is never delivered now. The database is closed, so
    // nothing writes into the folder any more.
    if (m_running && !m_complete)
        QDir(m_folder).removeRecursively();
}

void BackupService::stop()
{
    m_cancel = true;
    m_pool.waitForDone();
}

void BackupService::backup(const QString &destination, QObject *context,
                           std::function<void(const BackupResult &)> done)
{
    auto reply = [this, hasContext = context != nullptr, context = QPointer<QObject>(context),
                  done = std::move(done)](BackupResult r) {
        if (hasContext && !context)
            return; // the caller is gone, and `done` may use it
        QTimer::singleShot(0, context ? context.data() : static_cast<QObject *>(this),
                           [r = std::move(r), done] { done(r); });
    };
    if (m_running || backend().inMaintenance()) {
        reply(failure(QStringLiteral("A backup or restore is already running")));
        return;
    }
    if (destination.isEmpty() || (!QDir(destination).exists() && !QDir().mkpath(destination))) {
        reply(failure(QStringLiteral("The backup folder could not be created")));
        return;
    }
    QDir parent(destination);
    QString name = QStringLiteral("Panbooru-backup-") +
                   QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString folder = parent.filePath(name);
    for (int n = 2; QFileInfo::exists(folder); ++n)
        folder = parent.filePath(name + QStringLiteral("-%1").arg(n));
    if (!QDir().mkpath(folder)) {
        reply(failure(QStringLiteral("The backup folder could not be created")));
        return;
    }

    m_running = true;
    m_folder = folder;
    m_complete = false;
    m_cancel = false;
    backend().setMaintenance(true); // writes are refused from here on
    // Preferences are read here, on the GUI thread; the pool only writes the file.
    const std::unique_ptr<QSettings> source = m_settings();
    source->setFallbacksEnabled(false); // on macOS they are the preferences of the whole system
    const QJsonObject settings = exportSettings(*source);

    auto finish = [this, folder, reply](BackupResult r) {
        r.folder = folder;
        if (!r.ok)
            QDir(folder).removeRecursively();
        backend().setMaintenance(false);
        m_running = false;
        emit finished(r);
        reply(std::move(r));
    };

    auto snapshotError = std::make_shared<QString>();
    backend().db().run(
        [target = folder + QStringLiteral("/library.sqlite"), snapshotError](QSqlDatabase &db) {
            // A consistent copy of the live database, WAL included, without stopping the DB thread.
            QSqlQuery q(db);
            if (!q.exec(QStringLiteral("vacuum into ") + sqlQuote(target)))
                *snapshotError = q.lastError().text();
        },
        this, [this, folder, snapshotError, finish, settings] {
            if (!snapshotError->isEmpty()) {
                finish(failure(QStringLiteral("The library database could not be copied")));
                return;
            }
            const DataPaths paths = backend().paths();
            m_pool.start([this, folder, paths, finish, settings] {
                auto result = std::make_shared<BackupResult>();
                const QList<FileCopy> files = listFiles(paths.originals());
                qint64 bytes = 0;
                int copied = 0;
                QString error;
                bool ok = true;
                for (const FileCopy &f : files) {
                    if (m_cancel) {
                        error = QStringLiteral("Backup was cancelled");
                        ok = false;
                        break;
                    }
                    if (!copyFile(paths.originals() + QLatin1Char('/') + f.relative,
                                  folder + QStringLiteral("/originals/") + f.relative, f.size, &error)) {
                        ok = false;
                        break;
                    }
                    bytes += f.size;
                    ++copied;
                    const int total = int(files.size());
                    QMetaObject::invokeMethod(this, [this, copied, total] { emit progress(copied, total); },
                                              Qt::QueuedConnection);
                }
                int previews = 0;
                for (const FileCopy &f : ok ? listFiles(paths.coverPreviews()) : QList<FileCopy>()) {
                    const QString from = paths.coverPreviews() + QLatin1Char('/') + f.relative;
                    if (copyFile(from, folder + QStringLiteral("/cover-previews/") + f.relative, f.size,
                                 &error)) {
                        ++previews;
                    } else if (QFileInfo::exists(from)) { // else released since: no cover uses it
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    QFile prefs(folder + QStringLiteral("/settings.json"));
                    if (!prefs.open(QIODevice::WriteOnly) ||
                        prefs.write(QJsonDocument(settings).toJson()) < 0) {
                        error = QStringLiteral("The preferences could not be written");
                        ok = false;
                    }
                }
                if (ok) {
                    QJsonObject manifest{{"format", QLatin1String(kBackupFormat)},
                                         {"schemaVersion", store::latestVersion()},
                                         {"createdAt", QDateTime::currentMSecsSinceEpoch()},
                                         {"originals", copied},
                                         {"bytes", double(bytes)},
                                         {"coverPreviews", previews}};
                    QFile out(folder + QStringLiteral("/backup.json"));
                    if (!out.open(QIODevice::WriteOnly) ||
                        out.write(QJsonDocument(manifest).toJson()) < 0) {
                        error = QStringLiteral("The backup description could not be written");
                        ok = false;
                    }
                }
                m_complete = ok;
                result->ok = ok;
                result->error = error;
                result->originals = copied;
                result->bytes = bytes;
                result->coverPreviews = previews;
                result->schemaVersion = store::latestVersion();
                QMetaObject::invokeMethod(this, [finish, result] { finish(*result); }, Qt::QueuedConnection);
            });
        });
}

BackupResult inspectBackup(const QString &backupFolder)
{
    const QDir folder(backupFolder);
    QFile manifestFile(folder.filePath(QStringLiteral("backup.json")));
    if (!manifestFile.open(QIODevice::ReadOnly))
        return failure(QStringLiteral("This folder is not a Panbooru backup"));
    const QJsonObject manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    if (manifest.value(QStringLiteral("format")).toString() != QLatin1String(kBackupFormat))
        return failure(QStringLiteral("This folder is not a Panbooru backup"));
    const int version = manifest.value(QStringLiteral("schemaVersion")).toInt(-1);
    if (version < 0)
        return failure(QStringLiteral("This folder is not a Panbooru backup"));
    if (version > store::latestVersion())
        return failure(QStringLiteral("This backup was made by a newer Panbooru (library version %1, this "
                                      "build knows %2). Update Panbooru to restore it.")
                           .arg(version)
                           .arg(store::latestVersion()));
    const QString source = folder.filePath(QStringLiteral("library.sqlite"));
    if (!QFileInfo::exists(source))
        return failure(QStringLiteral("The backup has no library database"));

    // The database inside must agree with its description, and be intact.
    int actual = -1;
    bool intact = false;
    withConnection(source, true, [&](QSqlDatabase &db) {
        actual = schemaVersionOf(db);
        QSqlQuery q(db);
        intact = q.exec(QStringLiteral("pragma quick_check")) && q.next() &&
                 q.value(0).toString() == QLatin1String("ok");
        return true;
    });
    if (actual > store::latestVersion())
        return failure(QStringLiteral("This backup was made by a newer Panbooru (library version %1, this "
                                      "build knows %2). Update Panbooru to restore it.")
                           .arg(actual)
                           .arg(store::latestVersion()));
    if (actual < 0 || !intact)
        return failure(QStringLiteral("The backup's database is damaged"));

    BackupResult info;
    info.ok = true;
    info.folder = backupFolder;
    info.schemaVersion = actual;
    info.originals = manifest.value(QStringLiteral("originals")).toInt(-1); // -1: not described
    info.coverPreviews = manifest.value(QStringLiteral("coverPreviews")).toInt(-1);
    info.bytes = qint64(manifest.value(QStringLiteral("bytes")).toDouble());
    info.createdAt = qint64(manifest.value(QStringLiteral("createdAt")).toDouble());
    return info;
}

namespace
{
/// A preference of the app's own. On macOS the app's preferences can hold others too: the system's,
/// which a restore copied there from backups that still included them.
bool isOwnSetting(const QString &key)
{
    static const QStringList own{
        QStringLiteral("panbooru-"),  QStringLiteral("panbooru."), QStringLiteral("quick/"),
        QStringLiteral("workspace/"), QStringLiteral("viewer/"),   QStringLiteral("blacklist/"),
        QStringLiteral("searchDownload/")};
    return std::ranges::any_of(own, [&](const QString &prefix) { return key.startsWith(prefix); });
}
} // namespace

QJsonObject exportSettings(const QSettings &settings)
{
    QJsonObject out;
    for (const QString &key : settings.allKeys()) {
        if (!isOwnSetting(key))
            continue;
        const QJsonValue v = QJsonValue::fromVariant(settings.value(key));
        if (!v.isNull() && !v.isUndefined())
            out.insert(key, v);
    }
    return out;
}

void importSettings(QSettings &settings, const QJsonObject &values)
{
    for (auto it = values.begin(); it != values.end(); ++it) {
        if (isOwnSetting(it.key()))
            settings.setValue(it.key(), it.value().toVariant());
    }
    settings.sync();
}

BackupResult restoreBackup(const QString &backupFolder, const DataPaths &paths, QSettings *settings)
{
    const BackupResult info = inspectBackup(backupFolder);
    if (!info.ok)
        return info;
    const QDir folder(backupFolder);
    const QString source = folder.filePath(QStringLiteral("library.sqlite"));
    const int actual = info.schemaVersion;
    const int expected = info.originals;

    // Only an empty library may be replaced.
    if (QFileInfo::exists(paths.database())) {
        bool empty = true;
        const bool opened = withConnection(paths.database(), true, [&](QSqlDatabase &db) {
            for (const char *table : {"saved_items", "albums", "favorites", "saved_searches", "workspaces"}) {
                QSqlQuery q(db);
                if (q.exec(QStringLiteral("select count(*) from ") + QLatin1String(table)) && q.next() &&
                    q.value(0).toInt() > 0)
                    empty = false;
            }
            return true;
        });
        if (opened && !empty)
            return failure(QStringLiteral("The data folder already holds a library. Restore needs an empty one."));
    }
    if (!listFiles(paths.originals()).isEmpty())
        return failure(QStringLiteral("The data folder already holds originals. Restore needs an empty one."));

    // Originals first (they are the large, slow part), the database last: the library becomes
    // visible only when everything it points at is in place.
    BackupResult result;
    const QString sourceOriginals = folder.filePath(QStringLiteral("originals"));
    QString error;
    for (const FileCopy &f : listFiles(sourceOriginals)) {
        if (!copyFile(sourceOriginals + QLatin1Char('/') + f.relative,
                      paths.originals() + QLatin1Char('/') + f.relative, f.size, &error))
            return failure(error);
        result.bytes += f.size;
        ++result.originals;
    }
    if (expected >= 0 && expected != result.originals)
        return failure(QStringLiteral("The backup is incomplete: %1 of %2 originals found")
                           .arg(result.originals)
                           .arg(expected));
    const QString sourcePreviews = folder.filePath(QStringLiteral("cover-previews"));
    for (const FileCopy &f : listFiles(sourcePreviews)) {
        if (!copyFile(sourcePreviews + QLatin1Char('/') + f.relative,
                      paths.coverPreviews() + QLatin1Char('/') + f.relative, f.size, &error))
            return failure(error);
        ++result.coverPreviews;
    }
    if (info.coverPreviews >= 0 && info.coverPreviews != result.coverPreviews)
        return failure(QStringLiteral("The backup is incomplete: %1 of %2 cover previews found")
                           .arg(result.coverPreviews)
                           .arg(info.coverPreviews));

    QDir().mkpath(paths.root);
    for (const QString &suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")})
        QFile::remove(paths.database() + suffix);
    const QString part = paths.database() + QStringLiteral(".restore");
    QFile::remove(part);
    if (!QFile::copy(source, part) || !QFile::rename(part, paths.database()))
        return failure(QStringLiteral("The library database could not be restored"));

    // Derivatives are not in a backup; forget their rows so they regenerate.
    const bool cleaned = withConnection(paths.database(), false, [](QSqlDatabase &db) {
        QSqlQuery q(db);
        return q.exec(QStringLiteral("delete from derivatives"));
    });
    if (!cleaned)
        return failure(QStringLiteral("The restored library could not be opened"));
    if (settings) {
        QFile prefs(folder.filePath(QStringLiteral("settings.json")));
        if (prefs.open(QIODevice::ReadOnly)) // older backups have none
            importSettings(*settings, QJsonDocument::fromJson(prefs.readAll()).object());
    }
    result.ok = true;
    result.folder = backupFolder;
    result.schemaVersion = actual;
    return result;
}

namespace
{
QString pendingFile(const DataPaths &paths)
{
    return paths.root + QStringLiteral("/restore-pending.json");
}
/// Written whole and flushed to the disk before it replaces the old file.
bool writeJson(const QString &path, const QJsonObject &o)
{
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) >= 0 && f.commit();
}
/// What a restore replaces, relative to the data root.
QStringList libraryEntries()
{
    return {QStringLiteral("library.sqlite"), QStringLiteral("library.sqlite-wal"),
            QStringLiteral("library.sqlite-shm"), QStringLiteral("originals"),
            QStringLiteral("derivatives"), QStringLiteral("cover-previews")};
}
/// Also true for a link whose target is missing.
bool present(const QString &path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}
/// Undoes a restore that moved the library to `aside`: every entry that got there moves back over
/// what the restore wrote. `entries` are those the library had before; one that is not in `aside`
/// was never moved and stays. Can be repeated after an interruption. False when something could
/// not be moved back; it is still in `aside` then.
bool putBack(const QDir &root, const QString &aside, const QStringList &entries)
{
    const QDir from(aside);
    if (!from.exists())
        return true; // nothing was moved yet, or everything is back
    bool ok = true;
    for (const QString &entry : libraryEntries()) {
        const bool moved = present(from.filePath(entry));
        if (!moved && entries.contains(entry))
            continue;
        const QString target = root.filePath(entry);
        if (const QFileInfo info(target); info.isDir() && !info.isSymLink())
            QDir(target).removeRecursively();
        else
            QFile::remove(target);
        if (moved && !QFile::rename(from.filePath(entry), target))
            ok = false;
    }
    root.rmdir(aside); // only when it is empty
    return ok;
}
} // namespace

BackupResult scheduleRestore(const QString &backupFolder, const DataPaths &paths)
{
    BackupResult info = inspectBackup(backupFolder);
    if (!info.ok)
        return info;
    QDir().mkpath(paths.root);
    if (!writeJson(pendingFile(paths), QJsonObject{{"folder", QDir(backupFolder).absolutePath()}}))
        return failure(QStringLiteral("The restore could not be scheduled"));
    return info;
}

bool restorePending(const DataPaths &paths)
{
    return QFileInfo::exists(pendingFile(paths));
}

bool applyPendingRestore(const DataPaths &paths, BackupResult *outcome, QSettings *settings)
{
    QFile pending(pendingFile(paths));
    if (!pending.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject recorded = QJsonDocument::fromJson(pending.readAll()).object();
    pending.close();
    const QString folder = recorded.value("folder").toString();
    const QDir root(paths.root);
    BackupResult result;
    const auto fail = [&](const QString &error, const QString &aside, const QStringList &entries) {
        const bool back = putBack(root, aside, entries);
        result = failure(error);
        if (!back)
            result.replaced = aside;
    };

    if (const QString started = recorded.value("aside").toString(); !started.isEmpty()) {
        // The app ended during this restore. It is undone, never tried again.
        fail(QStringLiteral("Panbooru was closed before it was done."), root.filePath(started),
             recorded.value("entries").toVariant().toStringList());
    } else {
        const QString base = QStringLiteral("Replaced-library-") +
                             QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        QString name = base;
        for (int n = 2; present(root.filePath(name)); ++n)
            name = base + QStringLiteral("-%1").arg(n);
        const QString aside = root.filePath(name);
        QStringList entries;
        for (const QString &entry : libraryEntries())
            if (present(root.filePath(entry)))
                entries.append(entry);
        // Recorded before anything moves, so that the next start can undo an interrupted restore.
        bool ok = writeJson(pendingFile(paths), {{"folder", folder},
                                                 {"aside", name},
                                                 {"entries", QJsonArray::fromStringList(entries)}}) &&
                  root.mkpath(name);
        for (const QString &entry : std::as_const(entries))
            ok = ok && QFile::rename(root.filePath(entry), QDir(aside).filePath(entry));
        if (!ok) {
            fail(QStringLiteral("The current library could not be moved aside."), aside, entries);
        } else {
            result = restoreBackup(folder, paths, settings);
            if (!result.ok)
                fail(result.error, aside, entries);
            else if (entries.isEmpty())
                root.rmdir(aside);
            else
                result.replaced = aside;
        }
    }
    QFile::remove(pendingFile(paths));
    result.folder = folder;
    if (outcome)
        *outcome = result;
    return true;
}

} // namespace panbooru::backend::jobs
