#include "router.h"

#include <QEventLoop>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <memory>

namespace panbooru::backend
{

Result Result::success(QJsonValue data, int status)
{
    Result r;
    r.ok = true;
    r.status = status;
    r.data = std::move(data);
    return r;
}

Result Result::failure(int status, const QString &code, const QString &message, bool retryable)
{
    Result r;
    r.ok = false;
    r.status = status;
    r.code = code;
    r.message = message;
    r.retryable = retryable;
    return r;
}

void Router::add(const QString &method, const QString &pattern, Handler handler)
{
    m_routes.push_back({method.toUpper(),
                        pattern.split(QLatin1Char('/'), Qt::SkipEmptyParts), std::move(handler)});
}

void Router::dispatch(const QString &method, const QString &pathAndQuery, const QJsonValue &body,
                      Reply reply) const
{
    const int q = pathAndQuery.indexOf(QLatin1Char('?'));
    Request req;
    req.method = method.toUpper();
    req.path = q < 0 ? pathAndQuery : pathAndQuery.left(q);
    if (q >= 0)
        req.query = QUrlQuery(pathAndQuery.mid(q + 1));
    req.body = body;
    if (m_gate && req.method != QLatin1String("GET") && req.method != QLatin1String("HEAD") &&
        req.method != QLatin1String("PAGEDATA") && req.path.startsWith(QLatin1String("/api/library/")) &&
        m_gate()) {
        reply(Result::failure(503, QStringLiteral("UNAVAILABLE"),
                              QStringLiteral("Library is in maintenance"), true));
        return;
    }
    const QStringList parts = req.path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const Route &route : m_routes) {
        if (route.method != req.method || route.segments.size() != parts.size())
            continue;
        QVariantMap params;
        bool match = true;
        for (int i = 0; i < parts.size() && match; ++i) {
            const QString &seg = route.segments.at(i);
            if (seg.startsWith(QLatin1Char(':')))
                params.insert(seg.mid(1), QUrl::fromPercentEncoding(parts.at(i).toUtf8()));
            else
                match = seg == parts.at(i);
        }
        if (!match)
            continue;
        req.params = params;
        route.handler(req, std::move(reply));
        return;
    }
    reply(Result::notFound(QStringLiteral("No route for %1 %2").arg(req.method, req.path)));
}

Result Router::call(const QString &method, const QString &pathAndQuery, const QJsonValue &body,
                    int timeoutMs) const
{
    QEventLoop loop;
    auto out = std::make_shared<Result>(Result::failure(0, "TIMEOUT", "Timed out"));
    auto done = std::make_shared<bool>(false);
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    dispatch(method, pathAndQuery, body, [&, out, done](const Result &r) {
        *out = r;
        *done = true;
        QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
    });
    if (!*done)
        loop.exec();
    return *out;
}

} // namespace panbooru::backend
