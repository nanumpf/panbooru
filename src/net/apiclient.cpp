#include "net/apiclient.h"

#include "net/cookiejar.h"
#include "backend/log.h"

#include "core/devalue.h"

#include <QJsonArray>

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

namespace panbooru::net
{

ApiClient::ApiClient(const QString &cookieFile, QObject *parent)
    : QObject(parent), m_network(new QNetworkAccessManager(this)),
      m_jar(new PersistentCookieJar(cookieFile, this)),
      m_serverUrl(QStringLiteral("http://127.0.0.1:3000"))
{
    m_network->setCookieJar(m_jar);
    m_jar->setParent(this); // setCookieJar reparents; keep ownership explicit.
    m_network->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

ApiClient::~ApiClient()
{
    cancelAll();
}

void ApiClient::setServerUrl(const QUrl &url)
{
    QUrl normalized = url.adjusted(QUrl::StripTrailingSlash);
    if (normalized == m_serverUrl)
        return;
    cancelAll();
    m_serverUrl = normalized;
    emit serverUrlChanged();
}

QUrl ApiClient::resolve(const QString &pathAndQuery) const
{
    QString path = pathAndQuery;
    if (!path.startsWith(QLatin1Char('/')))
        path.prepend(QLatin1Char('/'));
    QString base = m_serverUrl.toString(QUrl::StripTrailingSlash);
    while (base.endsWith(QLatin1Char('/'))) // a bare "http://host:port/" keeps its root slash
        base.chop(1);
    return QUrl(base + path, QUrl::StrictMode);
}

QNetworkRequest ApiClient::buildRequest(const QString &pathAndQuery, int timeoutMs) const
{
    QNetworkRequest req(resolve(pathAndQuery));
    req.setTransferTimeout(timeoutMs);
    req.setRawHeader("Accept", "application/json");
    // Invariant: no Origin header, ever. Qt does not add one; make sure nobody else does either.
    Q_ASSERT(!req.hasRawHeader("Origin"));
    return req;
}

quint64 ApiClient::request(const QByteArray &method, const QString &pathAndQuery,
                           const QJsonValue &body, QObject *context, Callback callback,
                           Options options)
{
    return send(method, pathAndQuery, body, context, std::move(callback), options, false);
}

quint64 ApiClient::pageData(const QString &route, const QString &query, QObject *context,
                            Callback callback)
{
    QString path = route.isEmpty() ? QStringLiteral("/") : route;
    if (!path.startsWith(QLatin1Char('/')))
        path.prepend(QLatin1Char('/'));
    if (!path.endsWith(QLatin1Char('/')))
        path.append(QLatin1Char('/'));
    path += QStringLiteral("__data.json");
    if (!query.isEmpty())
        path += (query.startsWith(QLatin1Char('?')) ? QString() : QStringLiteral("?")) + query;
    return send("GET", path, QJsonValue::Undefined, context, std::move(callback), Options{}, true);
}

quint64 ApiClient::send(const QByteArray &method, const QString &pathAndQuery,
                        const QJsonValue &body, QObject *context, Callback callback,
                        Options options, bool isPageData)
{
    QNetworkRequest req = buildRequest(pathAndQuery, options.timeoutMs);
    QByteArray payload;
    const bool hasBody = !body.isUndefined() && !body.isNull();
    // SvelteKit's CSRF guard answers 403 "Cross-site <METHOD> form submissions are forbidden" to
    // any mutation that has no Origin header (we never send one) and does not declare a non-form
    // content type. Every mutating request therefore says it is JSON, even without a body.
    const bool mutation = method != "GET" && method != "HEAD";
    if (hasBody || mutation)
        req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
    if (!hasBody && mutation)
        payload = QByteArrayLiteral("{}");
    if (hasBody) {
        payload = body.isObject()  ? QJsonDocument(body.toObject()).toJson(QJsonDocument::Compact)
                  : body.isArray() ? QJsonDocument(body.toArray()).toJson(QJsonDocument::Compact)
                                   : QByteArray();
    }
    QNetworkReply *reply = m_network->sendCustomRequest(req, method, payload);
    const quint64 id = m_nextId++;
    m_inflight.insert(id, reply);
    qCDebug(lcApi).noquote() << method << redact(pathAndQuery);

    QPointer<QObject> guard(context);
    const bool hasContext = context != nullptr;
    connect(reply, &QNetworkReply::finished, this,
            [this, id, reply, guard, hasContext, callback = std::move(callback), options,
             isPageData, method, pathAndQuery]() {
                m_inflight.remove(id);
                reply->deleteLater();
                const int status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                ApiResult result;
                if (reply->error() == QNetworkReply::OperationCanceledError && status == 0) {
                    result.code = QStringLiteral("ABORTED");
                    result.message = QStringLiteral("Request cancelled");
                } else {
                    const QByteArray bytes = reply->readAll();
                    result =
                        isPageData
                            ? parsePageData(status, bytes, reply->error(), reply->errorString())
                            : parse(status, bytes, reply->error(), reply->errorString());
                }
                if (status != 200 && status != 0)
                    qCDebug(lcApi).noquote() << "->" << status << result.code;
                // The server's logout does not send an expiring Set-Cookie (verified), so the
                // client drops the cookie itself.
                if (result.ok && method == "POST" &&
                    pathAndQuery.startsWith(QLatin1String("/api/auth/logout")))
                    m_jar->clear();
                const bool lostSession =
                    status == 401 || (isPageData && result.code == QLatin1String("UNAUTHORIZED"));
                if (lostSession && !options.quietUnauthorized) {
                    m_jar->clear();
                    emit unauthorized();
                }
                if (hasContext && !guard)
                    return;
                if (callback)
                    callback(result);
            });
    return id;
}

void ApiClient::notifyUnauthorized()
{
    m_jar->clear();
    emit unauthorized();
}

void ApiClient::cancel(quint64 id)
{
    if (auto reply = m_inflight.value(id))
        reply->abort();
}

void ApiClient::cancelAll()
{
    const auto replies = m_inflight.values();
    for (const auto &reply : replies)
        if (reply)
            reply->abort();
}

ApiResult ApiClient::parse(int status, const QByteArray &body, int networkError,
                           const QString &networkMessage)
{
    ApiResult result;
    result.status = status;
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
    const QJsonObject object = doc.object();
    result.requestId = object.value(QStringLiteral("requestId")).toString();

    if (status == 0) {
        const bool timeout = networkError == QNetworkReply::TimeoutError ||
                             networkError == QNetworkReply::OperationCanceledError;
        result.code = timeout ? QStringLiteral("TIMEOUT") : QStringLiteral("NETWORK");
        result.message =
            timeout ? QStringLiteral("The server did not answer in time") : redact(networkMessage);
        result.retryable = true;
        return result;
    }
    if (status >= 200 && status < 300) {
        if (parseError.error != QJsonParseError::NoError ||
            !object.contains(QStringLiteral("data"))) {
            if (body.isEmpty()) {
                result.ok = true; // 204-style success
                return result;
            }
            result.code = QStringLiteral("BAD_RESPONSE");
            result.message = QStringLiteral("The server sent an unexpected response");
            return result;
        }
        result.ok = true;
        result.data = object.value(QStringLiteral("data"));
        return result;
    }
    result.code = object.value(QStringLiteral("code")).toString();
    result.message = object.value(QStringLiteral("message")).toString();
    result.retryable =
        object.value(QStringLiteral("retryable")).toBool(status == 429 || status >= 500);
    if (result.code.isEmpty())
        result.code =
            status == 429 ? QStringLiteral("RATE_LIMITED") : QStringLiteral("HTTP_%1").arg(status);
    if (result.message.isEmpty())
        result.message = QStringLiteral("Request failed (%1)").arg(status);
    return result;
}

} // namespace panbooru::net

namespace panbooru::net
{

ApiResult ApiClient::parsePageData(int status, const QByteArray &body, int networkError,
                                   const QString &networkMessage)
{
    if (status == 0 || status == 401)
        return parse(status, body, networkError, networkMessage);
    ApiResult result;
    result.status = status;
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    const QString type = root.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("redirect")) {
        const QString location = root.value(QStringLiteral("location")).toString();
        result.code = location.startsWith(QLatin1String("/login")) ? QStringLiteral("UNAUTHORIZED")
                                                                   : QStringLiteral("REDIRECT");
        result.message = location;
        return result;
    }
    if (type == QLatin1String("error") || status >= 400) {
        const QJsonObject error = root.value(QStringLiteral("error")).toObject();
        result.status = root.value(QStringLiteral("status")).toInt(status >= 400 ? status : 500);
        result.code = result.status == 404 ? QStringLiteral("NOT_FOUND")
                                           : QStringLiteral("HTTP_%1").arg(result.status);
        result.message =
            error.value(QStringLiteral("message")).toString(QStringLiteral("Request failed"));
        return result;
    }
    if (type != QLatin1String("data")) {
        result.code = QStringLiteral("BAD_RESPONSE");
        result.message = QStringLiteral("The server sent unexpected page data");
        return result;
    }
    const QJsonArray nodes = root.value(QStringLiteral("nodes")).toArray();
    auto decode = [&](const QJsonValue &node) -> QJsonValue {
        const QJsonObject object = node.toObject();
        if (object.value(QStringLiteral("type")).toString() != QLatin1String("data"))
            return QJsonValue(QJsonValue::Null);
        const auto decoded = core::devalueUnflatten(object.value(QStringLiteral("data")));
        return decoded.ok ? decoded.value : QJsonValue(QJsonValue::Null);
    };
    // A load that throws (album not found) arrives as an error node inside a 200 response.
    for (const QJsonValue &node : nodes) {
        const QJsonObject object = node.toObject();
        if (object.value(QStringLiteral("type")).toString() != QLatin1String("error"))
            continue;
        const QJsonObject error = object.value(QStringLiteral("error")).toObject();
        result.status = error.value(QStringLiteral("status"))
                            .toInt(object.value(QStringLiteral("status")).toInt(500));
        result.code = result.status == 404 ? QStringLiteral("NOT_FOUND")
                                           : QStringLiteral("HTTP_%1").arg(result.status);
        result.message =
            error.value(QStringLiteral("message")).toString(QStringLiteral("Request failed"));
        result.retryable = result.status >= 500;
        return result;
    }
    QJsonObject data;
    data.insert(QStringLiteral("layout"),
                nodes.isEmpty() ? QJsonValue(QJsonValue::Null) : decode(nodes.first()));
    data.insert(QStringLiteral("page"),
                nodes.size() < 2 ? QJsonValue(QJsonValue::Null) : decode(nodes.last()));
    result.ok = true;
    result.data = data;
    return result;
}

} // namespace panbooru::net
