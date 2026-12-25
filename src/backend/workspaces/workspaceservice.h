#pragma once

#include "backend/backend.h"

namespace panbooru::backend
{

/// Workspaces (docs/NATIVE-PLAN.md section 8): named sets of open views plus a checkpoint.
///
/// One process owns the library (a lock file in main), so there are no leases: `open` stamps
/// `lastAccessedAt`, decides safe mode and returns the workspace; `close` puts safe mode back on
/// until the next workspace is opened.
///
/// Shapes: a summary is `{id, name, safeMode, updatedAt, lastAccessedAt}`; a workspace adds
/// `checkpoint` (core::checkpointToJson).
class WorkspaceService : public Service
{
    Q_OBJECT
public:
    static constexpr int kLimit = 20;
    static constexpr int kNameMax = 80;
    static constexpr qint64 kCheckpointMaxBytes = 8 * 1024 * 1024;

    explicit WorkspaceService(Backend &backend) : Service(backend) {}

    /// Trimmed, whitespace-collapsed name; empty when missing or over `kNameMax`.
    static QString cleanName(const QString &value);

    /// `{workspaces: [summary]}`, most recently opened first.
    void list(Reply reply);
    /// Creates and opens a workspace. BAD_REQUEST for an empty name, WORKSPACE_LIMIT past `kLimit`.
    void create(const QString &name, bool safeMode, Reply reply);
    /// The workspace. While a safe workspace is open, another workspace's checkpoint reads as
    /// empty (docs/SAFE-MODE-PLAN.md rule 5). NOT_FOUND when missing.
    void get(const QString &id, Reply reply);
    /// `{id, name}`. BAD_REQUEST, NOT_FOUND.
    void rename(const QString &id, const QString &name, Reply reply);
    /// `{id, deleted: true}`. NOT_FOUND.
    void remove(const QString &id, Reply reply);
    /// Opens the workspace: stamps lastAccessedAt, sets safe mode, returns the workspace.
    void open(const QString &id, Reply reply);
    /// No workspace is open any more: safe mode fails closed until the next `open`/`create`.
    void close();
    /// Stores `checkpoint` stamped `updatedAt` (ms) unless the stored one is newer:
    /// `{applied, updatedAt}`. BAD_REQUEST for an invalid checkpoint, PAYLOAD_TOO_LARGE past
    /// `kCheckpointMaxBytes`, NOT_FOUND.
    void writeCheckpoint(const QString &id, qint64 updatedAt, const QJsonValue &checkpoint,
                         Reply reply);
    /// The same write for a checkpoint already checked with `prepareCheckpoint` (its `text`).
    void writeCheckpointText(const QString &id, qint64 updatedAt, const QString &text, Reply reply);
    /// The same write, finished before returning. For quitting only (blocks on the DB thread).
    Result writeCheckpointNow(const QString &id, qint64 updatedAt, const QJsonValue &checkpoint);

    /// Validates `checkpoint` and serializes it into `text`, or returns why it can't be stored
    /// (BAD_REQUEST, PAYLOAD_TOO_LARGE). One past `kCheckpointMaxBytes` first loses its closed
    /// views, those closed longest ago first, until the rest fits. Touches no state, so callers may run it on any thread:
    /// for a large workspace it takes long enough to stall the GUI thread.
    static std::optional<Result> prepareCheckpoint(const QJsonValue &checkpoint, QString *text);
};

} // namespace panbooru::backend
