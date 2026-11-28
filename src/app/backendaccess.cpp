#include "backendaccess.h"

#include <QPointer>
#include <QUrl>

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

void dispatch(QObject *context, const QString &method, const QString &pathAndQuery,
              const QJsonValue &body, std::function<void(const backend::Result &)> done)
{
    QPointer<QObject> guard(context);
    s_backend->router().dispatch(
        method, pathAndQuery, body, [guard, done = std::move(done)](const backend::Result &r) {
            if (!guard)
                return;
            QMetaObject::invokeMethod(
                guard.data(), [guard, done, r]() {
                    if (guard)
                        done(r);
                },
                Qt::QueuedConnection);
        });
}

QString encodeSegment(const QString &value)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(value));
}

} // namespace panbooru::app
