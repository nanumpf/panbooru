#include "result.h"

#include <QHash>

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

Result Result::error(const QString &code, const QString &message, bool retryable)
{
    // Legacy statuses for callers that still read `status` during the router migration.
    static const QHash<QString, int> statuses{
        {"BAD_REQUEST", 400},        {"NOT_FOUND", 404},          {"CONFLICT", 409},
        {"WORKSPACE_LIMIT", 409},    {"SAFE_MODE", 403},          {"PAYLOAD_TOO_LARGE", 413},
        {"RATE_LIMITED", 429},       {"UNAVAILABLE", 503},        {"SECRET_UNAVAILABLE", 503},
        {"SOURCE_AUTH_REQUIRED", 502}, {"UPSTREAM_INVALID", 502}, {"UPSTREAM_UNAVAILABLE", 502},
        {"TIMEOUT", 0}};
    return failure(statuses.value(code, 500), code, message, retryable);
}

} // namespace panbooru::backend
