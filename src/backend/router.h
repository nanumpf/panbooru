#pragma once

#include "backend/result.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QUrlQuery>
#include <QVariantMap>
#include <functional>
#include <vector>

namespace panbooru::backend
{

struct Request {
    QString method; ///< GET POST PUT PATCH DELETE, or PAGEDATA (see Router).
    QString path;   ///< Without query, e.g. /api/library/albums/abc.
    QUrlQuery query;
    QJsonValue body = QJsonValue::Undefined;
    QVariantMap params; ///< Path parameters from the pattern (":id" -> params["id"]).
};

using Handler = std::function<void(const Request &, Reply)>;

/// In-process replacement for the HTTP API. Routes keep the legacy paths (docs/API.md and
/// docs/api/*.json describe the shapes) so QML pages work unchanged during migration; Phase B
/// replaces them with typed controllers.
///
/// - Patterns: "/api/library/albums/:id/items" ( ":name" matches one path segment ).
/// - Handlers may reply synchronously or later, from any thread; `Router::dispatch` delivers the
///   reply on the caller's thread when `context` is given.
/// - Page data (replacing SvelteKit `__data.json`): method "PAGEDATA", pattern is the page route
///   ("/favorites", "/albums/:id"); the reply data is `{layout: {...}, page: {...}}`.
/// - Unmatched routes reply 404 NOT_FOUND.
class Router
{
public:
    void add(const QString &method, const QString &pattern, Handler handler);

    /// While `blocked()` is true, every mutation under /api/library/ (anything but GET/HEAD and
    /// PAGEDATA) replies 503 UNAVAILABLE "Library is in maintenance" (backup and restore).
    void setMutationGate(std::function<bool()> blocked) { m_gate = std::move(blocked); }

    /// `pathAndQuery` like "/api/library/albums?x=1". Calls `reply` exactly once.
    void dispatch(const QString &method, const QString &pathAndQuery, const QJsonValue &body,
                  Reply reply) const;

    /// Used by tests: dispatch and wait (spins an event loop up to `timeoutMs`).
    Result call(const QString &method, const QString &pathAndQuery,
                const QJsonValue &body = QJsonValue::Undefined, int timeoutMs = 10000) const;

private:
    struct Route {
        QString method;
        QStringList segments; ///< Pattern segments; ":x" are parameters.
        Handler handler;
    };
    std::vector<Route> m_routes;
    std::function<bool()> m_gate;
};

} // namespace panbooru::backend
