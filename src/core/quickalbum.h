#pragma once

#include <QHash>
#include <QJsonValue>
#include <QString>
#include <optional>

namespace panbooru::core
{

/// Port of the pure parts of `quick-album.svelte.ts`. A view can hold one target album; S and the
/// album button toggle the post in it without opening the picker. Targets are persisted by the
/// caller (QSettings key `quick/albums` as JSON, `quick/advance` as bool).

struct QuickAlbum {
    QString id;
    QString name;

    bool operator==(const QuickAlbum &) const = default;
};

enum class QuickResult { Add, Remove, Failed, Noop, Gone };

inline constexpr qint64 kQuickUndoMs = 60'000;

/// `readTargets`: validate stored JSON (`{viewId: {id, name}}`), dropping malformed entries.
QHash<QString, QuickAlbum> readQuickTargets(const QJsonValue &parsed);
QJsonValue quickTargetsToJson(const QHash<QString, QuickAlbum> &targets);

class QuickAlbumState
{
public:
    std::optional<QuickAlbum> target(const QString &viewId) const;
    void setTarget(const QString &viewId, const std::optional<QuickAlbum> &album);
    void setTargets(const QHash<QString, QuickAlbum> &targets) { m_targets = targets; }
    const QHash<QString, QuickAlbum> &targets() const { return m_targets; }

    /// Advance to the next post after a quick add (default on; stored as "0" when off).
    bool advance() const { return m_advance; }
    void setAdvance(bool on) { m_advance = on; }

    struct Pending {
        QString albumId;
        QString itemId;
        qint64 at = 0;
    };
    bool hasUndo(qint64 nowMs) const;
    /// A removal from `albumId` forgets an undo that belongs to the same album.
    void afterRemove(const QString &albumId);
    /// After an add: remember the new membership row (or nothing when it was not found).
    void afterAdd(const QString &albumId, const std::optional<QString> &itemId, qint64 nowMs);
    /// The pending undo when it is still fresh; always clears it.
    std::optional<Pending> takeUndo(qint64 nowMs);

private:
    QHash<QString, QuickAlbum> m_targets;
    bool m_advance = true;
    std::optional<Pending> m_pending;
};

} // namespace panbooru::core
