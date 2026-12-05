#include "blacklistservice.h"

#include <QSqlError>
#include <QSqlQuery>
#include <memory>
#include <optional>

namespace panbooru::backend
{
namespace
{
/// Runs `work` on the DB thread and replies on the service's thread with what it returned.
template <class F> void runDb(Backend &backend, QObject *context, Reply reply, F work)
{
    auto out = std::make_shared<Result>(Result::internal("Database unavailable"));
    backend.db().run([out, work = std::move(work)](QSqlDatabase &db) { *out = work(db); }, context,
                     [out, reply = std::move(reply)] { reply(*out); });
}

Result missing()
{
    return Result::notFound(QStringLiteral("Workspace not found"));
}

/// The workspace's switch, or nothing when the workspace does not exist.
std::optional<bool> useGlobal(QSqlDatabase &db, const QString &workspaceId)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select blacklist_global from workspaces where id = ?"));
    q.addBindValue(workspaceId);
    if (!q.exec() || !q.next())
        return std::nullopt;
    return q.value(0).toInt() != 0;
}

QJsonObject listJson(const QString &scope, const QString &text)
{
    return {{"scope", scope}, {"text", text}, {"count", core::parseList(text).list.size()}};
}

/// Recomputes the held workspace's effective list after a change to `scope`.
void refreshHeld(Backend &backend, QSqlDatabase &db, const QString &scope)
{
    const QString held = backend.blacklistWorkspace();
    if (held.isEmpty() || (scope != BlacklistService::kGlobalScope && scope != held))
        return;
    backend.setBlacklist(held, BlacklistService::effective(db, held));
}
} // namespace

QString BlacklistService::listText(QSqlDatabase &db, const QString &scope)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select text from blacklist_lists where scope = ?"));
    q.addBindValue(scope);
    if (!q.exec() || !q.next())
        return {};
    return q.value(0).toString();
}

core::BlacklistList BlacklistService::effective(QSqlDatabase &db, const QString &workspaceId)
{
    const auto global = useGlobal(db, workspaceId);
    if (!global)
        return {};
    return core::effectiveList(core::parseList(listText(db, kGlobalScope)).list, *global,
                               core::parseList(listText(db, workspaceId)).list);
}

void BlacklistService::claim(Backend &backend, QSqlDatabase &db, const QString &workspaceId)
{
    backend.setBlacklist(workspaceId, effective(db, workspaceId));
}

void BlacklistService::lists(const QString &workspaceId, Reply reply)
{
    runDb(backend(), this, std::move(reply), [workspaceId](QSqlDatabase &db) {
        const auto global = useGlobal(db, workspaceId);
        if (!global)
            return missing();
        return Result::success(
            QJsonObject{{"global", listJson(kGlobalScope, listText(db, kGlobalScope))},
                        {"workspace", listJson(workspaceId, listText(db, workspaceId))},
                        {"useGlobal", *global}});
    });
}

void BlacklistService::saveList(const QString &scope, const QString &text, Reply reply)
{
    if (refuseWrite(reply))
        return;
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, scope, text](QSqlDatabase &db) {
        if (scope != kGlobalScope && !useGlobal(db, scope))
            return missing();
        QSqlQuery q(db);
        q.prepare(QStringLiteral("insert into blacklist_lists (scope, text) values (?, ?) "
                                 "on conflict (scope) do update set text = excluded.text"));
        q.addBindValue(scope);
        // A null QString binds as SQL NULL; the column is NOT NULL.
        q.addBindValue(text.isNull() ? QStringLiteral("") : text);
        if (!q.exec())
            return Result::internal(q.lastError().text());
        refreshHeld(be, db, scope);
        return Result::success(listJson(scope, text));
    });
}

void BlacklistService::setUseGlobal(const QString &workspaceId, bool on, Reply reply)
{
    if (refuseWrite(reply))
        return;
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, workspaceId, on](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("update workspaces set blacklist_global = ? where id = ?"));
        q.addBindValue(on ? 1 : 0);
        q.addBindValue(workspaceId);
        if (!q.exec())
            return Result::internal(q.lastError().text());
        if (q.numRowsAffected() < 1)
            return missing();
        refreshHeld(be, db, workspaceId);
        return Result::success(QJsonObject{{"id", workspaceId}, {"useGlobal", on}});
    });
}

} // namespace panbooru::backend
