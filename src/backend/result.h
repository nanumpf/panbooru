#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <functional>

namespace panbooru::backend
{

/// Outcome of one asynchronous service call: `data` on success, otherwise a machine-readable
/// `code` ("BAD_REQUEST", "NOT_FOUND", "CONFLICT", "SAFE_MODE", "UNAVAILABLE", ...) and a
/// human-readable `message`. `extra` carries additional error fields (for example `matchId` on a
/// saved-search conflict).
struct Result {
    int status = 200; ///< Legacy HTTP-style status; removed once the router is gone.
    bool ok = true;
    QJsonValue data;
    QString code;
    QString message;
    bool retryable = false;
    QJsonObject extra;

    static Result success(QJsonValue data = QJsonObject(), int status = 200);
    static Result failure(int status, const QString &code, const QString &message,
                          bool retryable = false);
    /// A failure identified by `code` alone.
    static Result error(const QString &code, const QString &message, bool retryable = false);
    static Result badRequest(const QString &message) { return error("BAD_REQUEST", message); }
    static Result notFound(const QString &message = "Not found")
    {
        return error("NOT_FOUND", message);
    }
    static Result internal(const QString &message) { return error("INTERNAL", message); }
    /// Library writes are refused while a backup or restore runs.
    static Result maintenance()
    {
        return error("UNAVAILABLE", "Library is in maintenance", true);
    }
};

/// Called exactly once with the outcome, on the service's thread (the GUI thread) unless a
/// service documents otherwise. Callers that need another thread wrap it (app::replyOn).
using Reply = std::function<void(const Result &)>;

} // namespace panbooru::backend
