#include "workspaceservice.h"

#include "core/workspace.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <memory>

namespace panbooru::backend
{
namespace
{
QJsonObject summary(QSqlQuery &q)
{
    return {{"id", q.value(0).toString()},
            {"name", q.value(1).toString()},
            {"updatedAt", double(q.value(2).toLongLong())},
            {"lastAccessedAt", double(q.value(3).toLongLong())},
            {"heldByOther", false}};
}

/// The workspace with its checkpoint. A stored checkpoint that no longer parses reads as empty.
QJsonObject record(QSqlQuery &q)
{
    const QJsonDocument stored = QJsonDocument::fromJson(q.value(4).toString().toUtf8());
    const auto checkpoint =
        core::parseCheckpoint(stored.isObject() ? QJsonValue(stored.object()) : QJsonValue());
    return {{"id", q.value(0).toString()},
            {"name", q.value(1).toString()},
            {"updatedAt", double(q.value(2).toLongLong())},
            {"lastAccessedAt", double(q.value(3).toLongLong())},
            {"checkpoint",
             core::checkpointToJson(checkpoint ? *checkpoint : core::emptyCheckpoint())}};
}

constexpr const char *kSelect =
    "select id, name, updated_at, last_accessed_at, checkpoint from workspaces where id = ?";

QString compact(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

/// Runs `work` on the DB thread and replies on the service's thread with what it returned.
template <class F> void runDb(Backend &backend, QObject *context, Reply reply, F work)
{
    auto out = std::make_shared<Result>(Result::failure(500, "INTERNAL", "Database unavailable"));
    backend.db().run([out, work = std::move(work)](QSqlDatabase &db) { *out = work(db); }, context,
                     [out, reply = std::move(reply)] { reply(*out); });
}

Result missing()
{
    return Result::notFound(QStringLiteral("Workspace not found"));
}
} // namespace

QString WorkspaceService::cleanName(const QJsonValue &value)
{
    if (!value.isString())
        return {};
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    const QString name = value.toString().trimmed().replace(spaces, QStringLiteral(" "));
    return name.isEmpty() || name.size() > kNameMax ? QString() : name;
}

void WorkspaceService::registerRoutes(Router &router)
{
    router.add("GET", "/api/workspaces", [this](const Request &r, Reply c) { list(r, std::move(c)); });
    router.add("POST", "/api/workspaces",
               [this](const Request &r, Reply c) { create(r, std::move(c)); });
    router.add("GET", "/api/workspaces/:id",
               [this](const Request &r, Reply c) { get(r, std::move(c)); });
    router.add("PATCH", "/api/workspaces/:id",
               [this](const Request &r, Reply c) { rename(r, std::move(c)); });
    router.add("DELETE", "/api/workspaces/:id",
               [this](const Request &r, Reply c) { remove(r, std::move(c)); });
    router.add("POST", "/api/workspaces/:id/claim",
               [this](const Request &r, Reply c) { claim(r, std::move(c)); });
    router.add("PUT", "/api/workspaces/:id/checkpoint",
               [this](const Request &r, Reply c) { writeCheckpoint(r, std::move(c)); });
    // No leases: these keep the QML session code working and always succeed.
    router.add("POST", "/api/workspaces/:id/heartbeat", [](const Request &, Reply reply) {
        reply(Result::success(
            QJsonObject{{"leaseUntil", double(QDateTime::currentMSecsSinceEpoch() + 45'000)}}));
    });
    router.add("POST", "/api/workspaces/:id/release", [](const Request &, Reply reply) {
        reply(Result::success(QJsonObject{{"released", true}}));
    });
}

void WorkspaceService::list(const Request &, Reply reply)
{
    runDb(backend(), this, std::move(reply), [](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral("select id, name, updated_at, last_accessed_at from workspaces "
                                   "order by last_accessed_at desc, created_at desc, id")))
            return Result::failure(500, "INTERNAL", q.lastError().text());
        QJsonArray items;
        while (q.next())
            items.append(summary(q));
        return Result::success(QJsonObject{{"workspaces", items}});
    });
}

void WorkspaceService::create(const Request &req, Reply reply)
{
    const QString name = cleanName(req.body.toObject().value("name"));
    if (name.isEmpty()) {
        reply(Result::badRequest(QStringLiteral("Name is required")));
        return;
    }
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, name](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.exec(QStringLiteral("select count(*) from workspaces"));
        if (q.next() && q.value(0).toInt() >= kLimit)
            return Result::failure(409, "WORKSPACE_LIMIT",
                                   QStringLiteral("Too many workspaces. Delete one first."));
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        q.prepare(QStringLiteral("insert into workspaces (id, name, checkpoint, updated_at, "
                                 "last_accessed_at, created_at) values (?, ?, ?, ?, ?, ?)"));
        q.addBindValue(id);
        q.addBindValue(name);
        q.addBindValue(compact(core::checkpointToJson(core::emptyCheckpoint())));
        q.addBindValue(now);
        q.addBindValue(now);
        q.addBindValue(now);
        if (!q.exec())
            return Result::failure(500, "INTERNAL", q.lastError().text());
        q.prepare(QString::fromLatin1(kSelect));
        q.addBindValue(id);
        q.exec();
        q.next();
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(record(q), 201);
    });
}

void WorkspaceService::get(const Request &req, Reply reply)
{
    const QString id = req.params.value("id").toString();
    runDb(backend(), this, std::move(reply), [id](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QString::fromLatin1(kSelect));
        q.addBindValue(id);
        if (!q.exec() || !q.next())
            return missing();
        return Result::success(record(q));
    });
}

void WorkspaceService::rename(const Request &req, Reply reply)
{
    const QString id = req.params.value("id").toString();
    const QString name = cleanName(req.body.toObject().value("name"));
    if (name.isEmpty()) {
        reply(Result::badRequest(QStringLiteral("Name is required")));
        return;
    }
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, id, name](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("update workspaces set name = ? where id = ?"));
        q.addBindValue(name);
        q.addBindValue(id);
        if (!q.exec() || q.numRowsAffected() < 1)
            return missing();
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(QJsonObject{{"id", id}, {"name", name}});
    });
}

void WorkspaceService::remove(const Request &req, Reply reply)
{
    const QString id = req.params.value("id").toString();
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, id](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("delete from workspaces where id = ?"));
        q.addBindValue(id);
        if (!q.exec() || q.numRowsAffected() < 1)
            return missing();
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(QJsonObject{{"id", id}, {"deleted", true}});
    });
}

void WorkspaceService::claim(const Request &req, Reply reply)
{
    const QString id = req.params.value("id").toString();
    runDb(backend(), this, std::move(reply), [id](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("update workspaces set last_accessed_at = ? where id = ?"));
        q.addBindValue(QDateTime::currentMSecsSinceEpoch());
        q.addBindValue(id);
        if (!q.exec() || q.numRowsAffected() < 1)
            return missing();
        q.prepare(QString::fromLatin1(kSelect));
        q.addBindValue(id);
        q.exec();
        q.next();
        return Result::success(record(q));
    });
}

void WorkspaceService::writeCheckpoint(const Request &req, Reply reply)
{
    const QString id = req.params.value("id").toString();
    const QJsonObject body = req.body.toObject();
    const QJsonValue updated = body.value("updatedAt");
    if (!updated.isDouble()) {
        reply(Result::badRequest(QStringLiteral("updatedAt is required")));
        return;
    }
    const auto checkpoint = core::parseCheckpoint(body.value("checkpoint"));
    if (!checkpoint) {
        reply(Result::badRequest(QStringLiteral("Checkpoint is invalid")));
        return;
    }
    const QString text = compact(core::checkpointToJson(*checkpoint));
    if (text.toUtf8().size() > kCheckpointMaxBytes) {
        reply(Result::failure(413, "PAYLOAD_TOO_LARGE", QStringLiteral("Checkpoint is too large")));
        return;
    }
    const qint64 updatedAt = qint64(updated.toDouble());
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, id, text, updatedAt](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("select updated_at from workspaces where id = ?"));
        q.addBindValue(id);
        if (!q.exec() || !q.next())
            return missing();
        const qint64 current = q.value(0).toLongLong();
        // Last write wins by the client's clock, as before.
        if (updatedAt < current)
            return Result::success(QJsonObject{{"applied", false}, {"updatedAt", double(current)}});
        q.prepare(
            QStringLiteral("update workspaces set checkpoint = ?, updated_at = ? where id = ?"));
        q.addBindValue(text);
        q.addBindValue(updatedAt);
        q.addBindValue(id);
        if (!q.exec())
            return Result::failure(500, "INTERNAL", q.lastError().text());
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(QJsonObject{{"applied", true}, {"updatedAt", double(updatedAt)}});
    });
}

void BootService::registerRoutes(Router &router)
{
    router.add("GET", "/health", [](const Request &, Reply reply) {
        reply(Result::success(QJsonObject{{"ok", true}}));
    });
    router.add("GET", "/api/ready", [](const Request &, Reply reply) {
        reply(Result::success(QJsonObject{{"database", "ok"}, {"key", "ok"}, {"storage", "ok"}}));
    });
    router.add("GET", "/api/auth/session", [](const Request &, Reply reply) {
        reply(Result::success(QJsonObject{{"authenticated", true}}));
    });
}

} // namespace panbooru::backend
