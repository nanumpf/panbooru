#include "result.h"

namespace panbooru::backend
{

Result Result::success(QJsonValue data)
{
    Result r;
    r.data = std::move(data);
    return r;
}

Result Result::error(const QString &code, const QString &message, bool retryable)
{
    Result r;
    r.ok = false;
    r.code = code;
    r.message = message;
    r.retryable = retryable;
    return r;
}

} // namespace panbooru::backend
