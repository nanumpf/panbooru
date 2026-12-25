#pragma once

#include "core/postkey.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

namespace panbooru::core
{

/// Port of the pure parts of `selection.svelte.ts` and `quick-album.svelte.ts`: multi-select
/// state per key (a key is a view id or album id), whole-query selection with exclusions, range
/// anchor, click semantics, and the request bodies for imports and exports. Network helpers
/// (fetching albums and memberships, uploading) stay with the controllers.

enum class SelectionSource { Gelbooru, Favorites, Album };

QString selectionSourceName(SelectionSource source);
SelectionSource selectionSourceFromName(const QString &name);

/// Applied query captured with a whole-query selection.
struct SelectionQuery {
    SelectionSource source = SelectionSource::Gelbooru;
    QString sourceAlbumId; ///< empty = none
    QString query;
    QStringList rating;
    QStringList media;
    QString sort;
    double seed = 0;
    /// Local calendar days; the server resolves them again for the import or export.
    QString postedFrom;
    QString postedTo;
    /// Native: the booru a remote search runs on (core::PostKey::booru). In request bodies only
    /// when it isn't Gelbooru.
    QString booru = kGelbooru;
    /// Native: a Multi-Booru search. It has no whole-search actions, so `selectLoaded` selects the
    /// loaded posts for it and never keeps the query.
    bool multi = false;
    /// Native: the view was searched without the tag blacklist, so its whole-search actions take
    /// the blacklisted posts too. In request bodies only when set.
    bool blacklistOff = false;

    bool operator==(const SelectionQuery &) const = default;
};

struct SelectionSnapshot {
    bool active = false;
    bool allQuery = false;
    int excluded = 0;
    int count = 0;
};

struct ClickEvent {
    bool shift = false;
    bool meta = false;
    bool ctrl = false;
};

enum class ClickResult { Open, Select };

struct ImportAction {
    QString operation;   ///< "add" or "remove"
    QString destination; ///< "favorite" or "album"
    QString albumId;
};

class SelectionStore
{
public:
    SelectionSnapshot snapshot(const QString &key) const;
    /// Sidebar badge: "All" for a whole query, otherwise the selected count; null when inactive.
    QString label(const QString &key) const; ///< isNull() when there is nothing to show
    bool isSelected(const QString &key, const QString &id) const;
    QStringList selectedIds(const QString &key, const QStringList &ordered) const;

    void exit(const QString &key);
    void deselectAll(const QString &key);
    void selectLoaded(const QString &key, const QStringList &ordered,
                      const std::optional<SelectionQuery> &query = std::nullopt);
    std::optional<SelectionQuery> selectionQuery(const QString &key) const;
    QStringList excludedIds(const QString &key) const;
    /// Newly loaded rows join a whole-query selection unless they were excluded.
    void adoptLoaded(const QString &key, const QStringList &ordered);
    void forgetIds(const QString &key, const QStringList &ids);
    ClickResult galleryClick(const QString &key, const QString &id, const QStringList &ordered,
                             const ClickEvent &event);
    /// Ids a drag carries: the whole selection when `id` is part of it, otherwise just `id`.
    QStringList carryDrag(const QString &key, const QString &id, const QStringList &ordered) const;

    /// One collection-import body for a whole-query selection; null otherwise.
    std::optional<QJsonObject> importRequest(const QString &key, const ImportAction &action,
                                             const QString &timeZone) const;
    /// Whole-query exports send the descriptor; an explicit selection sends its ids.
    std::optional<QJsonObject> exportRequest(const QString &key, const QStringList &explicitIds,
                                             const QString &timeZone) const;

private:
    struct Record {
        bool active = false;
        bool allQuery = false;
        QString anchor;
        bool hasAnchor = false;
        QSet<QString> ids;
        QStringList excludedOrder; ///< insertion order, like a JavaScript Set
        QSet<QString> excluded;
        std::optional<SelectionQuery> query;
    };
    Record &record(const QString &key) { return m_records[key]; }
    static void selectOne(Record &record, const QString &id);
    static void deselectOne(Record &record, const QString &id);
    static void clear(Record &record);
    bool selected(const Record *record, const QString &id) const;

    QHash<QString, Record> m_records;
};

QJsonObject selectionQueryBody(const SelectionQuery &query, const QStringList &excluded,
                               const QString &timeZone);

// --- Album membership planning (applyAlbumChoice's decision, without the HTTP calls) ---

struct AlbumMembership {
    QString albumId;
    QString itemId;
};

/// A post as it is dragged or toggled. `itemId` is a local library id.
struct DragPost {
    QString remoteId;
    QStringList tags;
    double width = 0;
    double height = 0;
    QString mediaRef;
    QString previewRef; ///< Native: lets the save record a video's upstream poster.
    QString rating;
    std::optional<double> score;
    std::optional<double> fileSize;
    std::optional<double> postedAt;
    QString itemId;
};

/// POST body for adding one post to an album (`membershipPayload`).
QJsonObject membershipPayload(const DragPost &post);

struct AlbumPlan {
    enum class Kind { Noop, Remove, Add };
    Kind kind = Kind::Noop;
    /// Remove: one `AlbumService::removeAlbumItem` per entry (the memberships
    /// of this album in order, duplicates included). Add: unused.
    QStringList removeItemIds;
};

/// Add when some of `posts` are missing from the album, remove when all of them are in it.
AlbumPlan planAlbumChange(const QString &albumId, qsizetype postCount,
                          const QList<AlbumMembership> &memberships);

/// Query (`itemId=` or `remoteId=`) for `AlbumService::albumMemberships` for one post, empty when
/// it has no id.
QString membershipQuery(const DragPost &post);

} // namespace panbooru::core
