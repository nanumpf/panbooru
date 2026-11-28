#include "net/downloader.h"

#include "net/apiclient.h"
#include "backend/log.h"
#include "net/streamproxy.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

namespace panbooru::net
{

namespace
{
constexpr qint64 kReadBuffer = 1024 * 1024;
}

double Download::progress() const
{
    if (m_state == State::Finished)
        return 1.0;
    if (m_total <= 0)
        return -1.0;
    return qBound(0.0, double(m_received) / double(m_total), 1.0);
}

void Download::cancel()
{
    if (m_state != State::Running)
        return;
    m_cancelRequested = true;
    if (m_reply)
        m_reply->abort(); // `finished` runs synchronously and settles the state
}

Downloader::Downloader(ApiClient *client, QObject *parent) : QObject(parent), m_client(client)
{
    const QString override = qEnvironmentVariable("PANBOORU_DOWNLOAD_DIR");
    m_directory = !override.isEmpty()
                      ? override
                      : QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (m_directory.isEmpty())
        m_directory = QDir::homePath();
}

Download *Downloader::get(const QString &pathAndQuery, const QString &suggestedName)
{
    if (!StreamProxy::isAllowedPath(pathAndQuery))
        return nullptr;
    return start("GET", pathAndQuery, QJsonValue::Undefined, suggestedName);
}

Download *Downloader::exportItems(const QJsonValue &body, const QString &suggestedName)
{
    return start("POST", QStringLiteral("/api/library/exports"), body, suggestedName);
}

Download *Downloader::find(quint64 id) const
{
    for (Download *d : m_downloads)
        if (d->id() == id)
            return d;
    return nullptr;
}

Download *Downloader::start(const QByteArray &method, const QString &pathAndQuery,
                            const QJsonValue &body, const QString &suggestedName)
{
    auto *d = new Download(m_nextId++, this);
    d->m_directory = m_directory;
    d->m_suggested = sanitizeFileName(suggestedName);
    if (d->m_suggested.isEmpty())
        d->m_suggested = QStringLiteral("download");
    d->m_name = d->m_suggested;
    m_downloads.append(d);
    emit downloadAdded(d);

    QNetworkRequest req = m_client->buildRequest(pathAndQuery, 60000);
    req.setRawHeader("Accept", "*/*");
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    QByteArray payload;
    if (method != "GET" && method != "HEAD") {
        req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
        if (body.isObject())
            payload = QJsonDocument(body.toObject()).toJson(QJsonDocument::Compact);
        else if (body.isArray())
            payload = QJsonDocument(body.toArray()).toJson(QJsonDocument::Compact);
    }
    qCDebug(lcApi).noquote() << "download" << method << redact(pathAndQuery);
    d->m_reply = method == "GET" ? m_client->network()->get(req)
                                 : m_client->network()->sendCustomRequest(req, method, payload);
    d->m_reply->setReadBufferSize(kReadBuffer);
    connect(d->m_reply, &QNetworkReply::readyRead, this, [this, d]() { onReadyRead(d); });
    connect(d->m_reply, &QNetworkReply::downloadProgress, this, [d](qint64 received, qint64 total) {
        Q_UNUSED(received)
        if (d->m_httpStatus >= 200 && d->m_httpStatus < 300 && total > 0 && d->m_total != total) {
            d->m_total = total;
            emit d->changed();
        }
    });
    connect(d->m_reply, &QNetworkReply::finished, this, [this, d]() { onFinished(d); });
    return d;
}

void Downloader::onReadyRead(Download *d)
{
    QNetworkReply *reply = d->m_reply;
    if (!reply || d->m_state != Download::State::Running)
        return;
    if (!d->m_headersSeen) {
        d->m_headersSeen = true;
        d->m_httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (d->m_httpStatus < 200 || d->m_httpStatus >= 300)
            return; // error body: collected in onFinished
        const QByteArray length = reply->rawHeader("Content-Length");
        if (!length.isEmpty())
            d->m_total = length.toLongLong();
        const QString fromHeader =
            Downloader::fileNameFromDisposition(reply->rawHeader("Content-Disposition"));
        if (!fromHeader.isEmpty())
            d->m_name = fromHeader;
        bool ok = false;
        const int omitted = reply->rawHeader("X-Panbooru-Export-Omitted").toInt(&ok);
        if (ok)
            d->m_omitted = omitted;
        const int included = reply->rawHeader("X-Panbooru-Export-Included").toInt(&ok);
        if (ok)
            d->m_included = included;
        QDir().mkpath(d->m_directory);
        d->m_path = QDir(d->m_directory).filePath(d->m_name + QStringLiteral(".part"));
        // A concurrent download with the same name must not share a part file.
        int n = 1;
        while (QFileInfo::exists(d->m_path))
            d->m_path =
                QDir(d->m_directory).filePath(d->m_name + QStringLiteral(".%1.part").arg(n++));
        d->m_file.setFileName(d->m_path);
        if (!d->m_file.open(QIODevice::WriteOnly)) {
            fail(d, QStringLiteral("DISK"),
                 QStringLiteral("Could not write to the download folder"));
            return;
        }
        d->m_file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        emit d->changed();
    }
    if (d->m_httpStatus < 200 || d->m_httpStatus >= 300)
        return;
    while (reply->bytesAvailable() > 0) {
        const QByteArray chunk = reply->read(256 * 1024);
        if (chunk.isEmpty())
            break;
        if (d->m_file.write(chunk) != chunk.size()) {
            fail(d, QStringLiteral("DISK"),
                 QStringLiteral("The download folder is full or not writable"));
            return;
        }
        d->m_received += chunk.size();
    }
    emit d->changed();
}

void Downloader::fail(Download *d, const QString &code, const QString &message)
{
    if (d->m_state != Download::State::Running)
        return;
    d->m_state = Download::State::Failed;
    d->m_errorCode = code;
    d->m_error = message;
    if (d->m_reply) {
        d->m_reply->disconnect(this);
        d->m_reply->abort();
        d->m_reply->deleteLater();
    }
    if (d->m_file.isOpen())
        d->m_file.close();
    if (!d->m_path.isEmpty())
        QFile::remove(d->m_path);
    emit d->changed();
    emit d->finished(false);
}

void Downloader::onFinished(Download *d)
{
    QNetworkReply *reply = d->m_reply;
    if (!reply || d->m_state != Download::State::Running)
        return;
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    d->m_httpStatus = status;

    if (d->m_cancelRequested) {
        d->m_state = Download::State::Cancelled;
        if (d->m_file.isOpen())
            d->m_file.close();
        if (!d->m_path.isEmpty())
            QFile::remove(d->m_path);
        d->m_path.clear();
        emit d->changed();
        emit d->finished(false);
        return;
    }
    if (status < 200 || status >= 300) {
        const ApiResult result =
            ApiClient::parse(status, reply->readAll(), reply->error(), reply->errorString());
        if (status == 401)
            m_client->notifyUnauthorized();
        fail(d, result.code, result.message);
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        fail(d, QStringLiteral("NETWORK"), redact(reply->errorString()));
        return;
    }
    // Drain what the last readyRead left behind (small bodies can finish without one).
    if (!d->m_headersSeen)
        onReadyRead(d);
    else if (reply->bytesAvailable() > 0)
        onReadyRead(d);
    if (d->m_state != Download::State::Running)
        return;
    if (!d->m_file.isOpen()) { // empty 2xx body: still produce an (empty) file
        d->m_path = QDir(d->m_directory).filePath(d->m_name + QStringLiteral(".part"));
        d->m_file.setFileName(d->m_path);
        QDir().mkpath(d->m_directory);
        if (!d->m_file.open(QIODevice::WriteOnly)) {
            fail(d, QStringLiteral("DISK"),
                 QStringLiteral("Could not write to the download folder"));
            return;
        }
    }
    if (d->m_total >= 0 && d->m_received != d->m_total) {
        fail(d, QStringLiteral("TRUNCATED"), QStringLiteral("The download ended early"));
        return;
    }
    d->m_file.flush();
    d->m_file.close();
    // Claim the first free name; QFile::rename never overwrites, so two finishing downloads
    // cannot clobber each other or a file the user already has.
    const QFileInfo base(d->m_name);
    for (int n = 0; n < 1000; ++n) {
        const QString fileName =
            n == 0
                ? d->m_name
                : QStringLiteral("%1 (%2)%3")
                      .arg(base.completeBaseName())
                      .arg(n)
                      .arg(base.suffix().isEmpty() ? QString() : QLatin1Char('.') + base.suffix());
        const QString target = QDir(d->m_directory).filePath(fileName);
        if (QFileInfo::exists(target))
            continue;
        if (QFile::rename(d->m_path, target)) {
            d->m_path = target;
            d->m_name = fileName;
            d->m_state = Download::State::Finished;
            emit d->changed();
            emit d->finished(true);
            return;
        }
    }
    fail(d, QStringLiteral("DISK"), QStringLiteral("Could not save the file"));
}

void Downloader::clearFinished()
{
    const auto list = m_downloads;
    for (Download *d : list)
        if (!d->isActive())
            remove(d->id());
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

QString Downloader::uniquePath(const QString &directory, const QString &fileName)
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
        if (!QFileInfo::exists(path))
            return path;
    }
}

} // namespace panbooru::net
