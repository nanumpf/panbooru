#include "backendaccess.h"

#include <QCoreApplication>
#include <QPointer>
#include <QThread>
#include <QUrl>
#include <memory>

namespace panbooru::app
{
namespace
{
backend::Backend *s_backend = nullptr;
}

backend::Backend *appBackend()
{
    return s_backend;
}

void setAppBackend(backend::Backend *backend)
{
    s_backend = backend;
}

backend::Reply replyOn(QObject *context, std::function<void(const backend::Result &)> done)
{
    using Done = std::function<void(const backend::Result &)>;
    QPointer<QObject> guard(context);
    QThread *home = context->thread();
    // Only the shared_ptr travels between threads; the callback stays in one heap slot.
    std::shared_ptr<Done> holder(new Done(std::move(done)), [guard, home](Done *d) {
        if (QThread::currentThread() == home) {
            delete d;
            return;
        }
        QObject *target = guard ? guard.data() : nullptr;
        if (!target && QCoreApplication::instance() && home == QCoreApplication::instance()->thread())
            target = QCoreApplication::instance();
        // With no object left on its thread, leaking it beats freeing it on the wrong one.
        if (target)
            QMetaObject::invokeMethod(target, [d] { delete d; }, Qt::QueuedConnection);
    });
    return [guard, holder](const backend::Result &r) {
        if (!guard)
            return;
        QMetaObject::invokeMethod(
            guard.data(), [guard, holder, r]() {
                if (guard)
                    (*holder)(r);
            },
            Qt::QueuedConnection);
    };
}

void dispatch(QObject *context, const QString &method, const QString &pathAndQuery,
              const QJsonValue &body, std::function<void(const backend::Result &)> done)
{
    s_backend->router().dispatch(method, pathAndQuery, body, replyOn(context, std::move(done)));
}

QString encodeSegment(const QString &value)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(value));
}

} // namespace panbooru::app
