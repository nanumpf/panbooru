#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <optional>

#include "core/navigation.h"

namespace panbooru::core
{

/// Port of `workspace.ts`: the checkpoint the client keeps per workspace and sends to the server
/// (`PUT /api/workspaces/:id/checkpoint`, JSON body, field `checkpoint`). Browser-only parts
/// (localStorage/sessionStorage keys, the old per-tab catalog, shared-record adoption and
/// history.state cursors) are not ported: the native client has no other tabs.
///
/// Parsing is lenient and mirrors the TypeScript sanitizer: unknown or malformed entries are
/// dropped, never reported.

inline constexpr int kCheckpointVersion = 1;
inline constexpr int kClosedLimit = 30;

/// A view as stored in a checkpoint: an ExplorationView plus its result order.
struct CheckpointView : ExplorationView {
    QString sort = QStringLiteral("Newest");
};

/// A temporary album open in this workspace, or one waiting to be reopened.
struct TemporaryAlbumEntry {
    QString id;
    QString query;
    QString sort = QStringLiteral("Newest");
    double scroll = 0;
    std::optional<ScrollAnchor> scrollAnchor;
    std::optional<QString> postId;
    ViewMode mode = ViewMode::Gallery;

    bool operator==(const TemporaryAlbumEntry &) const = default;
};

struct ClosedCheckpoint {
    enum class Kind { View, Album };
    Kind kind = Kind::View;
    CheckpointView view;       ///< when kind == View
    TemporaryAlbumEntry album; ///< when kind == Album
};

struct WorkspaceCheckpoint {
    int version = kCheckpointVersion;
    QList<CheckpointView> views;
    QString activeId;
    QList<TemporaryAlbumEntry> temporaryAlbums;
    QList<ClosedCheckpoint> closed;
};

/// `sanitize(draft)`: draft is `{views: [...], activeId, temporaryAlbums?, closed?}` with
/// untrusted contents. This is what `saveCheckpoint` returns in TypeScript.
WorkspaceCheckpoint sanitizeCheckpoint(const QJsonObject &draft);

/// `parseCheckpoint(value)`: sanitize an untrusted checkpoint from the network. Null when the
/// value is not an object. Does not check `version`.
std::optional<WorkspaceCheckpoint> parseCheckpoint(const QJsonValue &value);

/// `readCheckpoint`: like parseCheckpoint but requires `version == 1` (a stored local copy).
std::optional<WorkspaceCheckpoint> readCheckpoint(const QJsonValue &value);

/// `JSON.stringify(checkpoint)` shape, the body the server stores.
QJsonObject checkpointToJson(const WorkspaceCheckpoint &checkpoint);
QJsonObject checkpointViewToJson(const CheckpointView &view);
QJsonObject temporaryAlbumToJson(const TemporaryAlbumEntry &album);

/// A checkpoint with nothing open.
WorkspaceCheckpoint emptyCheckpoint();
bool checkpointHasContent(const WorkspaceCheckpoint &checkpoint);

/// `toCheckpointView`: what is kept of a view (posts are reduced to the persisted fields).
CheckpointView toCheckpointView(const ExplorationView &view);

/// `checkpointFromViews`: a draft object ready for `sanitizeCheckpoint` / `patchCheckpoint`.
QJsonObject checkpointFromViews(const QList<ExplorationView> &views, const QString &activeId);

/// `explorationViews`: checkpoint views back to live views.
QList<ExplorationView> explorationViews(const QList<CheckpointView> &views);

/// `patchCheckpoint`: merge the keys present in `patch` (`views`, `activeId`, `temporaryAlbums`,
/// `closed`; a missing or null key keeps `current`) and sanitize the result.
WorkspaceCheckpoint patchCheckpoint(const std::optional<WorkspaceCheckpoint> &current,
                                    const QJsonObject &patch);

/// `retainTemporaryAlbums`: keep album fields while the sidebar order changes. Unknown ids get a
/// blank entry.
WorkspaceCheckpoint retainTemporaryAlbums(const std::optional<WorkspaceCheckpoint> &current,
                                          const QStringList &ids);

std::optional<TemporaryAlbumEntry> temporaryAlbum(const std::optional<WorkspaceCheckpoint> &current,
                                                  const QString &id);

TemporaryAlbumEntry blankAlbum(const QString &id);

/// Name for a workspace created from a checkpoint: the active view's applied query, at most 80
/// characters, or "Workspace".
QString workspaceNameFor(const WorkspaceCheckpoint &checkpoint);

/// The first free default name: "Workspace", "Workspace 2", ... (case-insensitive).
QString defaultWorkspaceName(const QStringList &takenNames);

} // namespace panbooru::core
