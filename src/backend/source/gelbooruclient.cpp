#include "gelbooruclient.h"

#include "backend/backend.h"
#include "backend/log.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace panbooru::backend
{

GelbooruClient::GelbooruClient(Backend &backend, QObject *parent)
    : QObject(parent), m_backend(backend)
{
}

Credentials GelbooruClient::storedCredentials() const
{
    Credentials c;
    c.userId = m_backend.secrets().get(gelbooru_keys::userId);
    c.apiKey = m_backend.secrets().get(gelbooru_keys::apiKey);
    return c;
}

void GelbooruClient::appendCredentials(Params &params, const Credentials &credentials)
{
    if (!credentials.isComplete())
        return;
    params.push_back({QStringLiteral("user_id"), credentials.userId});
    params.push_back({QStringLiteral("api_key"), credentials.apiKey});
}

QUrl GelbooruClient::buildUrl(const Params &params)
{
    QUrl url(QStringLiteral("https://gelbooru.com/index.php"));
    QStringList parts{QStringLiteral("page=dapi"), QStringLiteral("json=1")};
    for (const auto &p : params)
        parts << QString::fromLatin1(QUrl::toPercentEncoding(p.first)) + QLatin1Char('=') +
                     QString::fromLatin1(QUrl::toPercentEncoding(p.second));
    url.setQuery(parts.join(QLatin1Char('&')), QUrl::StrictMode);
    return url;
}

QString GelbooruClient::redactedUrl(const QUrl &url)
{
    return redact(url.toString(QUrl::FullyEncoded));
}

void GelbooruClient::request(const Params &params, QObject *context,
                             std::function<void(UpstreamResult)> done,
                             const Credentials *override)
{
    m_lastForegroundMs = QDateTime::currentMSecsSinceEpoch();
    send(params, Format::Json, context, std::move(done), override);
}

void GelbooruClient::requestInBackground(const Params &params, QObject *context,
                                         std::function<void(UpstreamResult)> done)
{
    send(params, Format::Json, context, std::move(done), nullptr);
}

void GelbooruClient::requestXml(const Params &params, QObject *context,
                                std::function<void(UpstreamResult)> done)
{
    m_lastForegroundMs = QDateTime::currentMSecsSinceEpoch();
    send(params, Format::Xml, context, std::move(done), nullptr);
}

void GelbooruClient::send(const Params &params, Format format, QObject *context,
                          std::function<void(UpstreamResult)> done, const Credentials *override)
{
    SafeFetcher *fetcher = m_backend.fetcher();
    if (!fetcher) {
        UpstreamResult r;
        r.reason = UpstreamResult::Reason::Unavailable;
        done(r);
        return;
    }
    Credentials credentials;
    if (override) {
        credentials = *override;
    } else {
        credentials = storedCredentials();
        const SecretStore &secrets = m_backend.secrets();
        const bool unknown =
            !secrets.readable(gelbooru_keys::userId) || !secrets.readable(gelbooru_keys::apiKey);
        const bool partial = credentials.userId.isEmpty() != credentials.apiKey.isEmpty();
        if (unknown || partial) {
            QMetaObject::invokeMethod(
                context ? context : this,
                [done = std::move(done)] {
                    UpstreamResult r;
                    r.reason = UpstreamResult::Reason::Credentials;
                    done(r);
                },
                Qt::QueuedConnection);
            return;
        }
    }
    Params all = params;
    appendCredentials(all, credentials);
    const QUrl url = buildUrl(all);
    qCDebug(lcApi) << "gelbooru request" << redactedUrl(url);

    fetcher->fetch(url, FetchKind::Api, context,
                   [format, done = std::move(done)](const FetchResult &fr) {
        UpstreamResult r;
        using Reason = UpstreamResult::Reason;
        if (!fr.ok())
            qCDebug(lcApi) << "gelbooru request failed:" << fr.status << fr.errorCode << fr.error;
        if (fr.errorCode == QLatin1String("RATE_LIMITED")) {
            r.reason = Reason::RateLimited;
            r.retryAfterMs = fr.retryAfterMs;
        } else if (fr.status == 401 || fr.status == 403) {
            r.reason = Reason::Auth;
        } else if (!fr.errorCode.isEmpty() && fr.status == 0) {
            r.reason = Reason::Unavailable;
        } else if (!fr.ok()) {
            r.reason = Reason::Invalid;
        } else if (format == Format::Xml) {
            const QByteArray trimmed = fr.body.trimmed();
            if (trimmed.startsWith('<')) {
                r.ok = true;
                r.raw = trimmed;
            } else {
                r.reason = Reason::Invalid;
            }
        } else {
            const QByteArray trimmed = fr.body.trimmed();
            QJsonParseError err;
            const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &err);
            if (trimmed.startsWith('<') || err.error != QJsonParseError::NoError) {
                r.reason = Reason::Invalid;
            } else {
                r.ok = true;
                r.json = doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array());
            }
        }
        done(r);
    });
}

} // namespace panbooru::backend
