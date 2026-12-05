#pragma once

#include "backend/backend.h"
#include "core/blacklist.h"

namespace panbooru::backend
{

/// Tag blacklist storage (docs/features/tag-blacklist.md). Lists are stored as the editor's text
/// (comments and blank lines included) in `blacklist_lists`, one row per scope: `global` or a
/// workspace id. Each workspace has a switch for the global list (`workspaces.blacklist_global`,
/// on by default). Deleting a workspace deletes its list.
///
/// The held workspace's effective list lives on the Backend (`Backend::blacklist()`, readable
/// from any thread). `claim` sets it when a workspace is opened or created; `saveList` and
/// `setUseGlobal` set it again when they change it. Every change emits
/// `Backend::changed("blacklist")`.
///
/// Shapes: a list is `{scope, text, count}` (count: core::BlacklistList::size of the parsed
/// text). `lists` returns `{global: list, workspace: list, useGlobal}`.
class BlacklistService : public Service
{
    Q_OBJECT
public:
    static constexpr QLatin1StringView kGlobalScope{"global"};

    explicit BlacklistService(Backend &backend) : Service(backend) {}

    /// Both lists of a workspace and its switch. NOT_FOUND for an unknown workspace.
    void lists(const QString &workspaceId, Reply reply);
    /// Stores `text` as the list for `scope` ("global" or a workspace id) and replies with the
    /// list. An empty text stores an empty list. NOT_FOUND for an unknown workspace.
    void saveList(const QString &scope, const QString &text, Reply reply);
    /// Sets the workspace's "Use global blacklist" switch: `{id, useGlobal}`. NOT_FOUND.
    void setUseGlobal(const QString &workspaceId, bool useGlobal, Reply reply);

    /// DB thread only. The stored text for `scope` (empty when none is stored).
    static QString listText(QSqlDatabase &db, const QString &scope);
    /// DB thread only. The effective list of `workspaceId` (empty for an unknown workspace).
    static core::BlacklistList effective(QSqlDatabase &db, const QString &workspaceId);
    /// DB thread only. Makes `workspaceId` the held workspace for `Backend::blacklist()`.
    /// Called by WorkspaceService when it opens or creates a workspace, before it replies.
    static void claim(Backend &backend, QSqlDatabase &db, const QString &workspaceId);
};

} // namespace panbooru::backend
