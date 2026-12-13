#include "apibridge.h"

#include "appcontext.h"

#include "backend/downloader.h"
#include "downloads.h"
#include "backend/media/derivativeservice.h"
#include "backend/media/mediaref.h"

#include <QFile>
#include <QJsonDocument>
#include <QUrl>

ApiBridge::ApiBridge(panbooru::backend::Backend *backend, QObject *parent)
    : QObject(parent), m_backend(backend)
{
}

ApiBridge *ApiBridge::create(QQmlEngine *engine, QJSEngine *)
{
    auto *context = panbooru::app::AppContext::of(engine);
    Q_ASSERT(context);
    ApiBridge *bridge = context->bridge();
    QJSEngine::setObjectOwnership(bridge, QJSEngine::CppOwnership);
    return bridge;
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

panbooru::backend::Downloader *ApiBridge::downloader()
{
    if (!m_downloader) {
        m_downloader = new panbooru::backend::Downloader(m_backend, this);
        Downloads::restoreDirectory(m_downloader);
    }
    return m_downloader;
}

/// `/api/media/<ref>` or `/api/library/originals/<id>` -> MediaRef string; empty if not allowed.
QString mediaRefForPath(const QString &path)
{
    const int q = path.indexOf(QLatin1Char('?'));
    const QString p = q < 0 ? path : path.left(q);
    QString ref;
    if (p.startsWith(QLatin1String("/api/media/")))
        ref = QUrl::fromPercentEncoding(p.mid(11).toUtf8());
    else if (p.startsWith(QLatin1String("/api/library/originals/")))
        ref = panbooru::backend::MediaRef::item(QUrl::fromPercentEncoding(p.mid(23).toUtf8()));
    return ref.contains(QLatin1String("..")) ? QString() : ref;
}

QUrl ApiBridge::streamUrl(const QString &path)
{
    return m_resolved.value(mediaRefForPath(path));
}

void ApiBridge::resolveFile(const QString &path, const QJSValue &callback)
{
    QJSValue cb = callback;
    resolveFile(path, [cb](const QString &url) mutable {
        if (cb.isCallable())
            cb.call({url});
    });
}

void ApiBridge::resolveFile(const QString &path, std::function<void(const QString &)> reply)
{
    const QString ref = mediaRefForPath(path);
    auto *svc = m_backend->service<panbooru::backend::DerivativeService>();
    if (ref.isEmpty() || !svc) {
        reply(QString());
        return;
    }
    if (m_resolved.contains(ref) && QFile::exists(m_resolved.value(ref).toLocalFile())) {
        reply(m_resolved.value(ref).toString());
        return;
    }
    panbooru::backend::DerivativeService::Request req;
    req.ref = ref;
    svc->request(req, this, [this, ref, reply](const panbooru::backend::DerivativeService::Result &r) mutable {
        if (!r.ok) {
            reply(QString());
            return;
        }
        const QUrl url = QUrl::fromLocalFile(r.path);
        m_resolved.insert(ref, url);
        reply(url.toString());
    });
}

void ApiBridge::resolveStream(const QString &path, const QJSValue &callback)
{
    QJSValue cb = callback;
    resolveStream(path, [cb](const QString &url) mutable {
        if (cb.isCallable())
            cb.call({url});
    });
}

void ApiBridge::resolveStream(const QString &path, std::function<void(const QString &)> reply)
{
    const QString ref = mediaRefForPath(path);
    auto *svc = m_backend->service<panbooru::backend::DerivativeService>();
    if (ref.isEmpty() || !svc) {
        reply(QString());
        return;
    }
    if (m_resolved.contains(ref) && QFile::exists(m_resolved.value(ref).toLocalFile())) {
        reply(m_resolved.value(ref).toString());
        return;
    }
    auto answered = std::make_shared<bool>(false);
    panbooru::backend::DerivativeService::Request req;
    req.ref = ref;
    req.stream = [reply, answered](const QUrl &url) {
        if (std::exchange(*answered, true))
            return;
        reply(url.toString());
    };
    svc->request(req, this, [this, ref, reply, answered](const panbooru::backend::DerivativeService::Result &r) {
        if (r.ok)
            m_resolved.insert(ref, QUrl::fromLocalFile(r.path));
        if (std::exchange(*answered, true))
            return;
        reply(r.ok ? QUrl::fromLocalFile(r.path).toString() : QString());
    });
}

double ApiBridge::finishWith(panbooru::backend::Download *download, const QJSValue &callback)
{
    if (!download)
        return 0;
    if (callback.isCallable()) {
        QJSValue cb = callback;
        connect(download, &panbooru::backend::Download::finished, this,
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
                    out.setProperty(QStringLiteral("omitted"), download->omitted());
                    out.setProperty(QStringLiteral("cancelled"),
                                    download->state() == panbooru::backend::Download::State::Cancelled);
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
