#include "apibridge.h"

#include "appcontext.h"

#include "backend/downloader.h"
#include "downloads.h"
#include "backend/media/derivativeservice.h"
#include "backend/media/mediaref.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QThreadPool>
#include <QUrl>

#include <filesystem>
#include <memory>
#include <system_error>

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

QString linkSharedFile(const QString &source, const QString &dir, const QString &name)
{
    static const QRegularExpression unsafe(QStringLiteral("[^A-Za-z0-9._-]+"));
    QString base = QString(name).replace(unsafe, QStringLiteral("_"));
    while (base.startsWith(QLatin1Char('.')))
        base.remove(0, 1);
    if (base.isEmpty())
        base = QStringLiteral("panbooru");
    const QString suffix = QFileInfo(source).suffix();
    const QString target = dir + QLatin1Char('/') + base + (suffix.isEmpty() ? QString() : QLatin1Char('.') + suffix);
    if (!QFileInfo(source).isFile() || !QDir().mkpath(dir))
        return {};
    QFile::remove(target);
    std::error_code ec;
    std::filesystem::create_hard_link(source.toStdU16String(), target.toStdU16String(), ec);
    if (ec && !QFile::copy(source, target))
        return {};
    return target;
}

void ApiBridge::finishShare(quint64 id, const QStringList &urls, int missing)
{
    QJSValue cb = m_shareCallbacks.take(id);
    QJSEngine *engine = qjsEngine(this);
    if (!cb.isCallable() || !engine)
        return;
    QJSValue out = engine->newObject();
    QJSValue list = engine->newArray(uint(urls.size()));
    for (int i = 0; i < urls.size(); ++i)
        list.setProperty(quint32(i), urls.at(i));
    out.setProperty(QStringLiteral("urls"), list);
    out.setProperty(QStringLiteral("missing"), missing);
    cb.call({out});
}

void ApiBridge::shareFiles(const QVariantList &items, const QJSValue &callback)
{
    struct Pending {
        QStringList sources; ///< per item, "" when not on disk
        QStringList names;
        int left = 0;
    };
    auto *svc = m_backend->service<panbooru::backend::DerivativeService>();
    // The callback stays on this thread; the worker below only sees plain data.
    const quint64 id = ++m_shareSeq;
    m_shareCallbacks.insert(id, callback);
    if (!svc || items.isEmpty() || items.size() > kMaxSharedFiles) {
        finishShare(id, {}, 0);
        return;
    }
    auto pending = std::make_shared<Pending>();
    pending->left = int(items.size());
    for (const QVariant &v : items) {
        pending->sources << QString();
        pending->names << v.toMap().value(QStringLiteral("name")).toString();
    }
    const QString dir = m_backend->paths().cache + QStringLiteral("/share");
    const bool clear = !std::exchange(m_sharedCleared, true);
    for (int i = 0; i < items.size(); ++i) {
        const QString path = items.at(i).toMap().value(QStringLiteral("path")).toString();
        const QString ref = mediaRefForPath(path);
        auto done = [this, id, pending, i, path, dir, clear](const QString &file) {
            pending->sources[i] = file;
            if (file.isEmpty() && !mediaRefForPath(path).isEmpty())
                resolveFile(path, [](const QString &) {}); // into the cache for the next drag
            if (--pending->left > 0)
                return;
            QPointer<ApiBridge> self(this);
            QThreadPool::globalInstance()->start([self, id, pending, dir, clear]() {
                if (clear)
                    QDir(dir).removeRecursively();
                QStringList urls;
                int missing = 0;
                for (int k = 0; k < pending->sources.size(); ++k) {
                    const QString linked = pending->sources.at(k).isEmpty()
                        ? QString() : linkSharedFile(pending->sources.at(k), dir, pending->names.at(k));
                    if (linked.isEmpty())
                        ++missing;
                    else
                        urls << QUrl::fromLocalFile(linked).toString();
                }
                QMetaObject::invokeMethod(self.data(), [self, id, urls, missing] {
                    if (self)
                        self->finishShare(id, urls, missing);
                }, Qt::QueuedConnection);
            });
        };
        if (ref.isEmpty())
            done(QString());
        else
            svc->localFile(ref, this, done);
    }
}

double ApiBridge::openStream(const QString &path, const QJSValue &onUrl, const QJSValue &onEnd)
{
    return double(openStream(
        path,
        [cb = onUrl](const QString &url) mutable {
            if (cb.isCallable())
                cb.call({url});
        },
        [cb = onEnd](bool ok) mutable {
            if (cb.isCallable())
                cb.call({ok});
        }));
}

quint64 ApiBridge::openStream(const QString &path, std::function<void(const QString &)> onUrl,
                              std::function<void(bool)> onEnd)
{
    const QString ref = mediaRefForPath(path);
    auto *svc = m_backend->service<panbooru::backend::DerivativeService>();
    if (ref.isEmpty() || !svc) {
        onUrl(QString());
        onEnd(false);
        return 0;
    }
    if (m_resolved.contains(ref) && QFile::exists(m_resolved.value(ref).toLocalFile())) {
        onUrl(m_resolved.value(ref).toString());
        onEnd(true);
        return 0;
    }
    const quint64 handle = ++m_streamSeq;
    auto answered = std::make_shared<bool>(false);
    panbooru::backend::DerivativeService::Request req;
    req.ref = ref;
    req.stream = [this, handle, onUrl, answered](const QUrl &url) {
        if (m_streams.contains(handle) && !std::exchange(*answered, true))
            onUrl(url.toString());
    };
    const quint64 id = svc->request(req, this, [=, this](const panbooru::backend::DerivativeService::Result &r) {
        if (r.ok)
            m_resolved.insert(ref, QUrl::fromLocalFile(r.path));
        if (!m_streams.remove(handle))
            return; // closed
        if (!std::exchange(*answered, true))
            onUrl(r.ok ? QUrl::fromLocalFile(r.path).toString() : QString());
        onEnd(r.ok);
    });
    m_streams.insert(handle, id);
    return handle;
}

void ApiBridge::closeStream(double handle)
{
    const quint64 id = m_streams.take(quint64(handle));
    if (auto *svc = m_backend->service<panbooru::backend::DerivativeService>(); id && svc)
        svc->cancel(id);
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
