#include "apibridge.h"

#include "net/apiclient.h"
#include "net/cookiejar.h"
#include "net/downloader.h"
#include "net/streamproxy.h"

#include <QJsonDocument>
#include <QSettings>
#include <QUrl>

namespace
{
ApiBridge *s_instance = nullptr;
}

ApiBridge::ApiBridge(panbooru::net::ApiClient *client, QObject *parent)
    : QObject(parent), m_client(client)
{
    connect(m_client, &panbooru::net::ApiClient::serverUrlChanged, this,
            &ApiBridge::serverUrlChanged);
    connect(m_client, &panbooru::net::ApiClient::unauthorized, this, &ApiBridge::unauthorized);
}

ApiBridge *ApiBridge::create(QQmlEngine *, QJSEngine *)
{
    Q_ASSERT(s_instance);
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

void ApiBridge::setInstance(ApiBridge *bridge)
{
    s_instance = bridge;
}

QString ApiBridge::serverUrl() const
{
    return m_client->serverUrl().toString();
}

void ApiBridge::setServerUrl(const QString &url)
{
    m_client->setServerUrl(QUrl::fromUserInput(url));
    QSettings().setValue(QStringLiteral("server/url"), m_client->serverUrl().toString());
}

double ApiBridge::call(const QString &method, const QString &path, const QJSValue &body,
                       const QJSValue &callback)
{
    return send(method, path, body, callback, false);
}

double ApiBridge::callQuiet(const QString &method, const QString &path, const QJSValue &body,
                            const QJSValue &callback)
{
    return send(method, path, body, callback, true);
}

double ApiBridge::send(const QString &method, const QString &path, const QJSValue &body,
                       const QJSValue &callback, bool quiet)
{
    QJsonValue json = QJsonValue::Undefined;
    if (!body.isUndefined() && !body.isNull())
        json = QJsonValue::fromVariant(body.toVariant(QJSValue::ConvertJSObjects));
    panbooru::net::ApiClient::Options options;
    options.quietUnauthorized = quiet;
    const quint64 id = m_client->request(method.toUpper().toLatin1(), path, json, this,
                                         deliverTo(callback), options);
    return double(id);
}

double ApiBridge::pageData(const QString &route, const QString &query, const QJSValue &callback)
{
    return double(m_client->pageData(route, query, this, deliverTo(callback)));
}

panbooru::net::ApiClient::Callback ApiBridge::deliverTo(const QJSValue &callback)
{
    QJSValue cb = callback;
    return [this, cb](const panbooru::net::ApiResult &r) mutable {
        if (!cb.isCallable())
            return;
        QJSEngine *engine = qjsEngine(this);
        if (!engine)
            return;
        QJSValue out = engine->newObject();
        out.setProperty(QStringLiteral("ok"), r.ok);
        out.setProperty(QStringLiteral("status"), r.status);
        out.setProperty(QStringLiteral("data"), engine->toScriptValue(r.data.toVariant()));
        out.setProperty(QStringLiteral("code"), r.code);
        out.setProperty(QStringLiteral("message"), r.message);
        out.setProperty(QStringLiteral("retryable"), r.retryable);
        out.setProperty(QStringLiteral("requestId"), r.requestId);
        out.setProperty(QStringLiteral("aborted"), r.code == QLatin1String("ABORTED"));
        const QJSValue result = cb.call({out});
        if (result.isError())
            qWarning().noquote() << "Api callback error:" << result.toString()
                                 << result.property(QStringLiteral("lineNumber")).toInt();
    };
}

void ApiBridge::cancel(double id)
{
    m_client->cancel(quint64(id));
}

QString ApiBridge::image(const QString &path) const
{
    QString p = path;
    if (p.startsWith(QLatin1String("/api/")))
        p = p.mid(5);
    else if (p.startsWith(QLatin1Char('/')))
        p = p.mid(1);
    return QStringLiteral("image://api/") + p;
}

QString ApiBridge::encode(const QString &value) const
{
    return QString::fromLatin1(QUrl::toPercentEncoding(value));
}

void ApiBridge::clearSession()
{
    m_client->cookieJar()->clear();
}

panbooru::net::Downloader *ApiBridge::downloader()
{
    if (!m_downloader)
        m_downloader = new panbooru::net::Downloader(m_client, this);
    return m_downloader;
}

panbooru::net::StreamProxy *ApiBridge::streamProxy()
{
    if (!m_proxy)
        m_proxy = new panbooru::net::StreamProxy(m_client, this);
    return m_proxy;
}

QUrl ApiBridge::streamUrl(const QString &path)
{
    return streamProxy()->urlFor(path);
}

double ApiBridge::finishWith(panbooru::net::Download *download, const QJSValue &callback)
{
    if (!download)
        return 0;
    if (callback.isCallable()) {
        QJSValue cb = callback;
        connect(download, &panbooru::net::Download::finished, this,
                [this, download, cb](bool ok) mutable {
                    QJSEngine *engine = qjsEngine(this);
                    if (!engine)
                        return;
                    QJSValue out = engine->newObject();
                    out.setProperty(QStringLiteral("ok"), ok);
                    out.setProperty(QStringLiteral("path"), ok ? download->path() : QString());
                    out.setProperty(QStringLiteral("name"), download->name());
                    out.setProperty(QStringLiteral("message"), download->error());
                    out.setProperty(QStringLiteral("code"), download->errorCode());
                    out.setProperty(QStringLiteral("status"), download->httpStatus());
                    out.setProperty(QStringLiteral("omitted"), download->omitted());
                    out.setProperty(QStringLiteral("cancelled"),
                                    download->state() == panbooru::net::Download::State::Cancelled);
                    const QJSValue result = cb.call({out});
                    if (result.isError())
                        qWarning().noquote() << "Api download callback error:" << result.toString();
                });
    }
    return double(download->id());
}

double ApiBridge::download(const QString &path, const QString &suggestedName,
                           const QJSValue &callback)
{
    return finishWith(downloader()->get(path, suggestedName), callback);
}

double ApiBridge::exportItems(const QJSValue &body, const QString &suggestedName,
                              const QJSValue &callback)
{
    const QJsonValue json = QJsonValue::fromVariant(body.toVariant(QJSValue::ConvertJSObjects));
    return finishWith(downloader()->exportItems(json, suggestedName), callback);
}
