#include "downloads.h"

#include "appcontext.h"

#include "apibridge.h"
#include "backend/downloader.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>

using panbooru::backend::Download;
using panbooru::backend::Downloader;

namespace
{
constexpr auto dirKey = "panbooru-download-dir";
} // namespace

Downloads::Downloads(panbooru::backend::Downloader *downloader, QObject *parent)
    : QAbstractListModel(parent), m_downloader(downloader)
{
    for (Download *d : m_downloader->downloads()) {
        m_items.prepend(d);
        watch(d);
    }
    connect(m_downloader, &panbooru::backend::Downloader::downloadAdded, this, [this](Download *d) {
        beginInsertRows({}, 0, 0); // newest first
        m_items.prepend(d);
        watch(d);
        endInsertRows();
        emit countChanged();
        touch();
    });
    connect(m_downloader, &panbooru::backend::Downloader::downloadRemoved, this, [this](quint64 id) {
        const int row = rowOf(id);
        if (row < 0)
            return;
        beginRemoveRows({}, row, row);
        m_items.removeAt(row);
        endRemoveRows();
        emit countChanged();
        touch();
    });
}

Downloads *Downloads::create(QQmlEngine *engine, QJSEngine *)
{
    // One per engine, owned by it: a QML reload's new engine gets a fresh model, and the old
    // engine's goes with it instead of staying wired to the downloader.
    return new Downloads(panbooru::app::AppContext::of(engine)->bridge()->downloader());
}

void Downloads::watch(Download *d)
{
    connect(d, &Download::changed, this, [this, d]() {
        const int row = rowOf(d->id());
        if (row >= 0)
            emit dataChanged(index(row), index(row));
        touch();
    });
    connect(d, &Download::finished, this, [this, d](bool ok) {
        emit downloadFinished(double(d->id()), ok, ok ? d->path() : QString(), d->error());
    });
}

void Downloads::touch()
{
    const int active = activeCount();
    if (active != m_lastActive) {
        m_lastActive = active;
        emit activeCountChanged();
    }
    const double progress = activeProgress();
    if (progress != m_lastProgress) {
        m_lastProgress = progress;
        emit activeProgressChanged();
    }
}

int Downloads::rowOf(quint64 id) const
{
    for (qsizetype i = 0; i < m_items.size(); ++i)
        if (m_items.at(i)->id() == id)
            return int(i);
    return -1;
}

int Downloads::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant Downloads::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
        return {};
    const Download *d = m_items.at(index.row());
    switch (role) {
    case IdRole:
        return double(d->id());
    case NameRole:
        return d->name();
    case PathRole:
        return d->state() == Download::State::Finished ? d->path() : QString();
    case StateRole:
        switch (d->state()) {
        case Download::State::Running:
            return QStringLiteral("running");
        case Download::State::Finished:
            return QStringLiteral("finished");
        case Download::State::Failed:
            return QStringLiteral("failed");
        case Download::State::Cancelled:
            return QStringLiteral("cancelled");
        }
        return {};
    case ProgressRole:
        return d->progress();
    case ReceivedRole:
        return double(d->received());
    case TotalRole:
        return double(d->total());
    case ErrorTextRole:
        return d->error();
    case ErrorCodeRole:
        return d->errorCode();
    case OmittedRole:
        return d->omitted();
    default:
        return {};
    }
}

QHash<int, QByteArray> Downloads::roleNames() const
{
    return {
        {IdRole, "downloadId"},   {NameRole, "name"},           {PathRole, "path"},
        {StateRole, "state"},     {ProgressRole, "progress"},   {ReceivedRole, "received"},
        {TotalRole, "total"},     {ErrorTextRole, "errorText"}, {ErrorCodeRole, "errorCode"},
        {OmittedRole, "omitted"},
    };
}

int Downloads::activeCount() const
{
    int n = 0;
    for (const Download *d : m_items)
        n += d->isActive() ? 1 : 0;
    return n;
}

double Downloads::activeProgress() const
{
    double sum = 0;
    int n = 0;
    bool unknown = false;
    for (const Download *d : std::as_const(m_items)) {
        if (!d->isActive())
            continue;
        if (d->progress() < 0)
            unknown = true;
        else {
            sum += d->progress();
            ++n;
        }
    }
    return (n == 0 || unknown) ? -1.0 : sum / n;
}

QString Downloads::directory() const
{
    return m_downloader->directory();
}

void Downloads::setDirectory(const QString &directory)
{
    if (directoryLocked())
        return;
    const QString target =
        directory.isEmpty() ? Downloader::defaultDirectory() : QDir::cleanPath(directory);
    QSettings settings;
    if (target == Downloader::defaultDirectory())
        settings.remove(QLatin1String(dirKey));
    else
        settings.setValue(QLatin1String(dirKey), target);
    if (target == m_downloader->directory())
        return;
    m_downloader->setDirectory(target);
    emit directoryChanged();
}

QString Downloads::defaultDirectory() const
{
    return Downloader::defaultDirectory();
}

bool Downloads::customDirectory() const
{
    return m_downloader->directory() != Downloader::defaultDirectory();
}

bool Downloads::directoryLocked() const
{
    return Downloader::directoryOverridden();
}

void Downloads::restoreDirectory(Downloader *downloader)
{
    if (Downloader::directoryOverridden())
        return;
    const QString saved = QSettings().value(QLatin1String(dirKey)).toString();
    if (!saved.isEmpty())
        downloader->setDirectory(saved);
}

bool Downloads::chooseDirectory(const QUrl &folder)
{
    const QString path = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    if (path.isEmpty() || directoryLocked())
        return false;
    if (!QDir().mkpath(path))
        return false;
    const QFileInfo info(path);
    if (!info.isDir() || !info.isWritable())
        return false;
    setDirectory(info.absoluteFilePath());
    return true;
}

void Downloads::resetDirectory()
{
    setDirectory(QString());
}

void Downloads::cancel(double id)
{
    if (Download *d = m_downloader->find(quint64(id)))
        d->cancel();
}

void Downloads::cancelAll()
{
    for (Download *d : m_downloader->downloads())
        d->cancel();
}

void Downloads::remove(double id)
{
    m_downloader->remove(quint64(id));
}

void Downloads::clearFinished()
{
    m_downloader->clearFinished();
}

void Downloads::reveal(double id)
{
    const Download *d = m_downloader->find(quint64(id));
    if (!d || d->state() != Download::State::Finished)
        return;
#ifdef Q_OS_MACOS
    QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), d->path()});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(d->path()).absolutePath()));
#endif
}

void Downloads::open(double id)
{
    const Download *d = m_downloader->find(quint64(id));
    if (d && d->state() == Download::State::Finished)
        QDesktopServices::openUrl(QUrl::fromLocalFile(d->path()));
}
