#pragma once

#include "backend/backend.h"

namespace panbooru::backend
{

/// Workspaces (docs/NATIVE-PLAN.md section 8): named sets of open views plus a checkpoint.
///
/// Routes keep the legacy paths and shapes (docs/api/workspaces/*.json). The lease protocol is
/// gone (one process, guarded by a lock file in main): `claim` just stamps `lastAccessedAt` and
/// returns the workspace, `heartbeat` and `release` are successful no-ops, and `heldByOther` is
/// always false. `instanceId` fields are accepted and ignored.
class WorkspaceService : public Service
{
    Q_OBJECT
public:
    static constexpr int kLimit = 20;
    static constexpr int kNameMax = 80;
    static constexpr qint64 kCheckpointMaxBytes = 8 * 1024 * 1024;

    explicit WorkspaceService(Backend &backend) : Service(backend) {}
    void registerRoutes(Router &router) override;

    /// Trimmed, whitespace-collapsed name; empty when missing or over `kNameMax`.
    static QString cleanName(const QJsonValue &value);

private:
    void list(const Request &req, Reply reply);
    void create(const Request &req, Reply reply);
    void get(const Request &req, Reply reply);
    void rename(const Request &req, Reply reply);
    void remove(const Request &req, Reply reply);
    void claim(const Request &req, Reply reply);
    void writeCheckpoint(const Request &req, Reply reply);
};

/// Probes the QML boot sequence and dev tools still make (`/health`, `/api/ready`,
/// `/api/auth/session`). There is no authentication: the backend is always ready and always
/// "authenticated".
class BootService : public Service
{
    Q_OBJECT
public:
    explicit BootService(Backend &backend) : Service(backend) {}
    void registerRoutes(Router &router) override;
};

} // namespace panbooru::backend
