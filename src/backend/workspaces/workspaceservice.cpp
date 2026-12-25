#include "workspaceservice.h"

#include "backend/blacklist/blacklistservice.h"
#include "core/workspace.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <memory>
#include <optional>
#include <utility>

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
            {"safeMode", q.value(4).toInt() != 0}};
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
            {"safeMode", q.value(5).toInt() != 0},
            {"checkpoint",
             core::checkpointToJson(checkpoint ? *checkpoint : core::emptyCheckpoint())}};
}

constexpr const char *kSelect =
    "select id, name, updated_at, last_accessed_at, checkpoint, safe_mode from workspaces where id = ?";

QString compact(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

/// Runs `work` on the DB thread and replies on the service's thread with what it returned.
template <class F> void runDb(Backend &backend, QObject *context, Reply reply, F work)
{
    auto out = std::make_shared<Result>(Result::internal("Database unavailable"));
    backend.db().run([out, work = std::move(work)](QSqlDatabase &db) { *out = work(db); }, context,
                     [out, reply = std::move(reply)] { reply(*out); });
}

/// The checkpoint's posts, those of closed views too, were handed out by the source service in an
/// earlier run, with their ratings; remembering them lets restored remote thumbnails through the
/// safe-mode media gate (docs/SAFE-MODE-PLAN.md). A post without a General rating stays unsafe.
void rememberCheckpointRatings(RatingRegistry &ratings, const QJsonValue &checkpoint)
{
    QJsonArray views = checkpoint.toObject().value("views").toArray();
    // Last closed first, and the last rating remembered wins: older ones go before newer ones. A
    // closed album has no view.
    for (const QJsonValue &closed : checkpoint.toObject().value("closed").toArray())
        views.prepend(closed.toObject().value("view"));
    for (const QJsonValue &view : std::as_const(views)) {
        for (const QJsonValue &item : view.toObject().value("posts").toArray()) {
            const QJsonObject post = item.toObject();
            const QString rating = post.value("rating").toString();
            ratings.rememberPost(post.value("id").toString(), rating);
            for (const char *key : {"mediaRef", "previewRef", "sampleRef"}) {
                // Item refs too: they are judged by it once their item is purged.
                ratings.rememberRef(post.value(QLatin1String(key)).toString(), rating);
            }
        }
    }
}

/// Every remote media ref anywhere in a checkpoint (views, closed views, temporary albums).
void collectRemoteRefs(const QJsonValue &value, QStringList *out)
{
    if (value.isArray()) {
        for (const QJsonValue &v : value.toArray())
            collectRemoteRefs(v, out);
        return;
    }
    if (!value.isObject())
        return;
    const QJsonObject o = value.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (it.value().isString()) {
            const QString s = it.value().toString();
            if (it.key().endsWith(QLatin1String("Ref")) && s.startsWith(QLatin1String("r:")))
                out->append(s);
        } else {
            collectRemoteRefs(it.value(), out);
        }
    }
}

/// Why `q` found or changed no workspace: there is none, or the statement failed (a full disk).
Result missing(const QSqlQuery &q)
{
    if (q.lastError().isValid())
        return Result::internal(q.lastError().text());
    return Result::notFound(QStringLiteral("Workspace not found"));
}
} // namespace

QString WorkspaceService::cleanName(const QString &value)
{
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    const QString name = value.trimmed().replace(spaces, QStringLiteral(" "));
    return name.isEmpty() || name.size() > kNameMax ? QString() : name;
}

void WorkspaceService::list(Reply reply)
{
    runDb(backend(), this, std::move(reply), [](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral("select id, name, updated_at, last_accessed_at, safe_mode from workspaces "
                                   "order by last_accessed_at desc, created_at desc, id")))
            return Result::internal(q.lastError().text());
        QJsonArray items;
        while (q.next())
            items.append(summary(q));
        return Result::success(QJsonObject{{"workspaces", items}});
    });
}

void WorkspaceService::create(const QString &rawName, bool safe, Reply reply)
{
    const QString name = cleanName(rawName);
    if (name.isEmpty()) {
        reply(Result::badRequest(QStringLiteral("Name is required")));
        return;
    }
    Backend &be = backend();
    QPointer<WorkspaceService> self(this);
    Reply opened = [self, reply = std::move(reply)](const Result &result) {
        // The new workspace is the open one.
        if (result.ok && self)
            self->backend().setSafeMode(result.data.toObject().value("safeMode").toBool());
        reply(result);
    };
    runDb(be, this, std::move(opened), [&be, name, safe](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.exec(QStringLiteral("select count(*) from workspaces"));
        if (q.next() && q.value(0).toInt() >= kLimit)
            return Result::error("WORKSPACE_LIMIT",
                                 QStringLiteral("Too many workspaces. Delete one first."));
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        q.prepare(QStringLiteral("insert into workspaces (id, name, checkpoint, updated_at, "
                                 "last_accessed_at, created_at, safe_mode) "
                                 "values (?, ?, ?, ?, ?, ?, ?)"));
        q.addBindValue(id);
        q.addBindValue(name);
        q.addBindValue(compact(core::checkpointToJson(core::emptyCheckpoint())));
        q.addBindValue(now);
        q.addBindValue(now);
        q.addBindValue(now);
        q.addBindValue(safe ? 1 : 0);
        if (!q.exec())
            return Result::internal(q.lastError().text());
        q.prepare(QString::fromLatin1(kSelect));
        q.addBindValue(id);
        q.exec();
        q.next();
        BlacklistService::claim(be, db, id);
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(record(q));
    });
}

void WorkspaceService::get(const QString &id, Reply reply)
{
    const bool safe = backend().safeMode();
    runDb(backend(), this, std::move(reply), [id, safe](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QString::fromLatin1(kSelect));
        q.addBindValue(id);
        if (!q.exec() || !q.next())
            return missing(q);
        QJsonObject workspace = record(q);
        // A safe workspace must not read the posts another workspace's views show
        // (docs/SAFE-MODE-PLAN.md rule 5). Opening that workspace returns them.
        if (safe && !workspace.value("safeMode").toBool())
            workspace.insert("checkpoint", core::checkpointToJson(core::emptyCheckpoint()));
        return Result::success(workspace);
    });
}

void WorkspaceService::rename(const QString &id, const QString &rawName, Reply reply)
{
    const QString name = cleanName(rawName);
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
            return missing(q);
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(QJsonObject{{"id", id}, {"name", name}});
    });
}

void WorkspaceService::remove(const QString &id, Reply reply)
{
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, id](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("delete from workspaces where id = ?"));
        q.addBindValue(id);
        if (!q.exec() || q.numRowsAffected() < 1)
            return missing(q);
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(QJsonObject{{"id", id}, {"deleted", true}});
    });
}

void WorkspaceService::open(const QString &id, Reply reply)
{
    QPointer<WorkspaceService> self(this);
    Reply opened = [self, reply = std::move(reply)](const Result &result) {
        // The open workspace decides safe mode before its first page loads.
        if (result.ok && self) {
            const QJsonObject workspace = result.data.toObject();
            rememberCheckpointRatings(self->backend().ratings(), workspace.value("checkpoint"));
            self->backend().setSafeMode(workspace.value("safeMode").toBool());
        }
        reply(result);
    };
    Backend &be = backend();
    runDb(be, this, std::move(opened), [&be, id](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("update workspaces set last_accessed_at = ? where id = ?"));
        q.addBindValue(QDateTime::currentMSecsSinceEpoch());
        q.addBindValue(id);
        q.exec(); // only orders the list: a workspace opens without it (a full disk)
        q.prepare(QString::fromLatin1(kSelect));
        q.addBindValue(id);
        if (!q.exec() || !q.next())
            return missing(q);
        const QJsonObject workspace = record(q);
        // The views' remote thumbnails resolve again.
        QStringList refs;
        collectRemoteRefs(workspace.value("checkpoint"), &refs);
        refs.removeDuplicates();
        be.remoteMedia().load(db, refs, QDateTime::currentMSecsSinceEpoch());
        BlacklistService::claim(be, db, id);
        emit be.changed(QStringLiteral("workspaces"));
        return Result::success(workspace);
    });
}

void WorkspaceService::close()
{
    backend().setSafeMode(true);
}

std::optional<Result> WorkspaceService::prepareCheckpoint(const QJsonValue &value, QString *text)
{
    const auto checkpoint = core::parseCheckpoint(value);
    if (!checkpoint)
        return Result::badRequest(QStringLiteral("Checkpoint is invalid"));
    QJsonObject json = core::checkpointToJson(*checkpoint);
    *text = compact(json);
    qint64 size = text->toUtf8().size();
    if (size <= kCheckpointMaxBytes)
        return std::nullopt;
    // Closed views give way, the ones closed first before the others.
    QJsonArray closed = json.value("closed").toArray();
    while (size > kCheckpointMaxBytes && !closed.isEmpty())
        size -= compact(closed.takeAt(closed.size() - 1).toObject()).toUtf8().size();
    json.insert("closed", closed);
    *text = compact(json);
    if (text->toUtf8().size() > kCheckpointMaxBytes)
        return Result::error("PAYLOAD_TOO_LARGE", QStringLiteral("Checkpoint is too large"));
    return std::nullopt;
}

namespace
{
Result storeCheckpoint(Backend &be, QSqlDatabase &db, const QString &id, const QString &text,
                       qint64 updatedAt)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select updated_at from workspaces where id = ?"));
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return missing(q);
    const qint64 current = q.value(0).toLongLong();
    if (updatedAt < current)
        return Result::success(QJsonObject{{"applied", false}, {"updatedAt", double(current)}});
    q.prepare(QStringLiteral("update workspaces set checkpoint = ?, updated_at = ? where id = ?"));
    q.addBindValue(text);
    q.addBindValue(updatedAt);
    q.addBindValue(id);
    if (!q.exec())
        return Result::internal(q.lastError().text());
    emit be.changed(QStringLiteral("workspaces"));
    return Result::success(QJsonObject{{"applied", true}, {"updatedAt", double(updatedAt)}});
}
} // namespace

void WorkspaceService::writeCheckpoint(const QString &id, qint64 updatedAt,
                                       const QJsonValue &checkpoint, Reply reply)
{
    QString text;
    if (const auto refused = prepareCheckpoint(checkpoint, &text)) {
        reply(*refused);
        return;
    }
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, id, text, updatedAt](QSqlDatabase &db) {
        return storeCheckpoint(be, db, id, text, updatedAt);
    });
}

void WorkspaceService::writeCheckpointText(const QString &id, qint64 updatedAt, const QString &text,
                                           Reply reply)
{
    Backend &be = backend();
    runDb(be, this, std::move(reply), [&be, id, text, updatedAt](QSqlDatabase &db) {
        return storeCheckpoint(be, db, id, text, updatedAt);
    });
}

Result WorkspaceService::writeCheckpointNow(const QString &id, qint64 updatedAt,
                                            const QJsonValue &checkpoint)
{
    QString text;
    if (const auto refused = prepareCheckpoint(checkpoint, &text))
        return *refused;
    Result out = Result::internal(QStringLiteral("Database unavailable"));
    Backend &be = backend();
    be.db().runBlocking(
        [&](QSqlDatabase &db) { out = storeCheckpoint(be, db, id, text, updatedAt); });
    return out;
}

} // namespace panbooru::backend
