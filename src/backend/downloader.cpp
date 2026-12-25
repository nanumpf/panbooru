#include "backend/downloader.h"

#include "backend/backend.h"
#include "backend/jobs/exportservice.h"
#include "backend/media/derivativeservice.h"
#include "backend/media/mediaref.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>

#include <utility>

namespace panbooru::backend
{

namespace
{
constexpr qint64 kChunk = 1024 * 1024;

} // namespace

/// The files being written, case-folded: a name is chosen before anything exists under it.
struct Downloader::Targets {
    QMutex mutex;
    QSet<QString> paths;
};

double Download::progress() const
{
    if (m_state == State::Finished)
        return 1.0;
    if (m_total <= 0)
        return -1.0;
    return qBound(0.0, double(m_received) / double(m_total), 1.0);
}

void Download::settle(State state, const QString &code, const QString &message)
{
    if (m_state != State::Running)
        return;
    m_state = state;
    m_errorCode = code;
    m_error = message;
    emit changed();
    emit finished(state == State::Finished);
}

void Download::cancel()
{
    if (m_state != State::Running)
        return;
    m_abort->store(true);
    if (m_onCancel)
        m_onCancel();
    settle(State::Cancelled, QStringLiteral("CANCELLED"), QStringLiteral("Cancelled"));
}

Downloader::Downloader(panbooru::backend::Backend *backend, QObject *parent)
    : QObject(parent), m_backend(backend), m_targets(std::make_shared<Targets>())
{
    m_directory = defaultDirectory();
}

QString Downloader::defaultDirectory()
{
    const QString override = qEnvironmentVariable("PANBOORU_DOWNLOAD_DIR");
    if (!override.isEmpty())
        return override;
    const QString d = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return d.isEmpty() ? QDir::homePath() : d;
}

bool Downloader::directoryOverridden()
{
    return !qEnvironmentVariableIsEmpty("PANBOORU_DOWNLOAD_DIR");
}

Download *Downloader::find(quint64 id) const
{
    for (Download *d : m_downloads)
        if (d->id() == id)
            return d;
    return nullptr;
}

Download *Downloader::create(const QString &suggestedName)
{
    auto *d = new Download(m_nextId++, this);
    d->m_directory = m_directory;
    d->m_suggested = sanitizeFileName(suggestedName);
    d->m_name = d->m_suggested.isEmpty() ? QStringLiteral("download") : d->m_suggested;
    m_downloads.append(d);
    emit downloadAdded(d);
    return d;
}

Download *Downloader::get(const QString &pathAndQuery, const QString &suggestedName)
{
    using panbooru::backend::DerivativeService;
    using panbooru::backend::MediaRef;
    const int q = pathAndQuery.indexOf(QLatin1Char('?'));
    const QString path = q < 0 ? pathAndQuery : pathAndQuery.left(q);
    QString ref;
    if (path.startsWith(QLatin1String("/api/media/")) && path.size() > 11)
        ref = QUrl::fromPercentEncoding(path.mid(11).toUtf8());
    else if (path.startsWith(QLatin1String("/api/library/originals/")) && path.size() > 23)
        ref = MediaRef::item(QUrl::fromPercentEncoding(path.mid(23).toUtf8()));
    if (ref.isEmpty() || ref.contains(QLatin1String("..")))
        return nullptr;
    auto *svc = m_backend->service<DerivativeService>();
    if (!svc)
        return nullptr;

    Download *d = create(suggestedName);
    QPointer<Download> guard(d);
    DerivativeService::Request req;
    req.ref = ref;
    req.progress = [guard](qint64 got, qint64 total) {
        if (!guard || !guard->isActive())
            return;
        guard->m_received = got;
        guard->m_total = total;
        emit guard->changed();
    };
    d->m_onCancel = [svc, guard] {
        if (guard && guard->m_request)
            svc->cancel(guard->m_request);
    };
    d->m_request = svc->request(req, d, [this, guard](const DerivativeService::Result &r) {
        if (!guard || !guard->isActive())
            return;
        guard->m_request = 0;
        if (!r.ok) {
            guard->settle(Download::State::Failed, r.code, r.error);
            return;
        }
        copyFile(guard, r.path);
    });
    return d;
}

void Downloader::copyFile(Download *d, const QString &source)
{
    QPointer<Download> guard(d);
    const QString suffix = QFileInfo(source).suffix();
    QString name = d->m_suggested.isEmpty() ? QFileInfo(source).fileName() : d->m_suggested;
    if (QFileInfo(name).suffix().isEmpty() && !suffix.isEmpty())
        name += QLatin1Char('.') + suffix;
    const QString directory = d->m_directory;
    const auto abort = d->m_abort;
    const auto targets = m_targets;
    d->m_name = name;
    d->m_received = 0;
    d->m_total = QFileInfo(source).size();
    emit d->changed();
    QThreadPool::globalInstance()->start([=] {
        QDir().mkpath(directory);
        std::shared_ptr<void> hold;
        const QString target = claimPath(targets, directory, name, &hold);
        const QString part = target + QStringLiteral(".part");
        QString failure;
        QFile in(source);
        QFile out(part);
        if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly)) {
            failure = QStringLiteral("Cannot write the download");
        } else {
            QByteArray buffer(kChunk, Qt::Uninitialized);
            qint64 done = 0;
            while (!in.atEnd() && !abort->load()) {
                const qint64 n = in.read(buffer.data(), buffer.size());
                if (n <= 0 || out.write(buffer.constData(), n) != n) {
                    failure = QStringLiteral("Cannot write the download");
                    break;
                }
                done += n;
                if (guard)
                    QMetaObject::invokeMethod(
                        guard.data(),
                        [guard, done] {
                            if (guard && guard->isActive()) {
                                guard->m_received = done;
                                emit guard->changed();
                            }
                        },
                        Qt::QueuedConnection);
            }
            out.close();
        }
        if (abort->load() || !failure.isEmpty()) {
            QFile::remove(part);
        } else if (!QFile::rename(part, target)) {
            QFile::remove(part);
            failure = QStringLiteral("Cannot finish the download");
        }
        if (!guard)
            return;
        QMetaObject::invokeMethod(
            guard.data(),
            [=] {
                if (!guard || !guard->isActive())
                    return;
                if (!failure.isEmpty()) {
                    guard->settle(Download::State::Failed, QStringLiteral("IO"), failure);
                    return;
                }
                guard->m_path = target;
                guard->m_name = QFileInfo(target).fileName();
                guard->m_received = guard->m_total;
                guard->settle(Download::State::Finished);
            },
            Qt::QueuedConnection);
    });
}

Download *Downloader::exportItems(const QJsonValue &body, const QString &suggestedName)
{
    using panbooru::backend::ExportOutcome;
    using panbooru::backend::ExportService;
    auto *svc = m_backend->service<ExportService>();
    if (!svc || !body.isObject())
        return nullptr;
    Download *d = create(suggestedName.isEmpty() ? QStringLiteral("panbooru.zip") : suggestedName);
    if (QFileInfo(d->m_name).suffix().isEmpty())
        d->m_name += QStringLiteral(".zip");
    d->m_omitted = 0;
    QDir().mkpath(d->m_directory);
    std::shared_ptr<void> hold;
    const QString dest = claimPath(m_targets, d->m_directory, d->m_name, &hold);
    d->m_name = QFileInfo(dest).fileName();
    QPointer<Download> guard(d);
    const auto abort = d->m_abort;
    svc->run(
        body.toObject(), dest, d,
        [guard](qint64 got, qint64 total) {
            if (!guard || !guard->isActive())
                return;
            guard->m_received = got;
            guard->m_total = total;
            emit guard->changed();
        },
        [guard](const ExportOutcome &o) {
            if (!guard || !guard->isActive())
                return;
            guard->m_omitted = int(o.omitted.size());
            guard->m_included = o.included;
            if (!o.ok) {
                guard->settle(Download::State::Failed, o.code, o.message);
                return;
            }
            guard->m_path = o.path;
            guard->m_received = guard->m_total = o.bytes;
            guard->settle(Download::State::Finished);
        },
        // The export keeps this until its file is in place, cancelled or not.
        [abort, hold] { return abort->load(); });
    return d;
}

void Downloader::clearFinished()
{
    const auto list = m_downloads;
    for (Download *d : list)
        if (!d->isActive())
            remove(d->id());
}

void Downloader::forgetAll()
{
    const auto list = std::exchange(m_downloads, {});
    for (Download *d : list) {
        emit downloadRemoved(d->id());
        // Nobody hears from it again; a running one finishes into the folder on its own.
        d->disconnect();
        if (d->isActive())
            connect(d, &Download::finished, d, &QObject::deleteLater);
        else
            d->deleteLater();
    }
}

void Downloader::remove(quint64 id)
{
    Download *d = find(id);
    if (!d || d->isActive())
        return;
    m_downloads.removeOne(d);
    emit downloadRemoved(id);
    d->deleteLater();
}

QString Downloader::sanitizeFileName(const QString &name)
{
    QString base = name;
    base.replace(QLatin1Char('\\'), QLatin1Char('/'));
    base = base.mid(base.lastIndexOf(QLatin1Char('/')) + 1);
    QString out;
    for (const QChar c : std::as_const(base))
        out += (c.unicode() < 0x20 || c == QLatin1Char(':') || c.unicode() == 0x7f)
                   ? QLatin1Char('_')
                   : c;
    out = out.trimmed();
    while (out.startsWith(QLatin1Char('.')))
        out.remove(0, 1);
    if (out.size() > 200)
        out.truncate(200);
    return out;
}

QString Downloader::fileNameFromDisposition(const QByteArray &header)
{
    if (header.isEmpty())
        return {};
    const QString text = QString::fromUtf8(header);
    // RFC 5987: filename*=UTF-8''percent%20encoded
    static const QRegularExpression extended(
        QStringLiteral(R"(filename\*\s*=\s*([^']*)'[^']*'([^;]+))"),
        QRegularExpression::CaseInsensitiveOption);
    const auto ext = extended.match(text);
    if (ext.hasMatch())
        return sanitizeFileName(QUrl::fromPercentEncoding(ext.captured(2).trimmed().toUtf8()));
    static const QRegularExpression quoted(
        QStringLiteral(R"re(filename\s*=\s*"((?:[^"\\]|\\.)*)")re"),
        QRegularExpression::CaseInsensitiveOption);
    const auto q = quoted.match(text);
    if (q.hasMatch()) {
        QString value = q.captured(1);
        value.replace(QRegularExpression(QStringLiteral(R"(\\(.))")), QStringLiteral("\\1"));
        return sanitizeFileName(value);
    }
    static const QRegularExpression bare(QStringLiteral(R"(filename\s*=\s*([^;\s]+))"),
                                         QRegularExpression::CaseInsensitiveOption);
    const auto b = bare.match(text);
    return b.hasMatch() ? sanitizeFileName(b.captured(1)) : QString();
}

QString Downloader::claimPath(const std::shared_ptr<Targets> &targets, const QString &directory,
                              const QString &fileName, std::shared_ptr<void> *hold)
{
    QMutexLocker lock(&targets->mutex);
    const QString path = uniquePath(directory, fileName, [&](const QString &candidate) {
        return targets->paths.contains(candidate.toCaseFolded());
    });
    const QString key = path.toCaseFolded();
    targets->paths.insert(key);
    *hold = std::shared_ptr<void>(nullptr, [targets, key](void *) {
        QMutexLocker lock(&targets->mutex);
        targets->paths.remove(key);
    });
    return path;
}

QString Downloader::uniquePath(const QString &directory, const QString &fileName,
                               const std::function<bool(const QString &path)> &taken)
{
    const QFileInfo base(fileName);
    for (int n = 0;; ++n) {
        const QString candidate =
            n == 0
                ? fileName
                : QStringLiteral("%1 (%2)%3")
                      .arg(base.completeBaseName())
                      .arg(n)
                      .arg(base.suffix().isEmpty() ? QString() : QLatin1Char('.') + base.suffix());
        const QString path = QDir(directory).filePath(candidate);
        if (!QFileInfo::exists(path) && !(taken && taken(path)))
            return path;
    }
}

} // namespace panbooru::backend
