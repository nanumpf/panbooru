#pragma once

#include "backend/backend.h"
#include "backend/source/gelbooruclient.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMutex>
#include <deque>
#include <functional>
#include <optional>

namespace panbooru::backend
{

/// Post notes (translations) for the viewer
/// (docs/superpowers/specs/2026-12-13-post-notes-design.md), asked from the post's booru
/// (SourceService::clientFor). A post whose booru has no client (not registered, switched off)
/// has no notes; nothing is asked or stored for it.
///
/// Saved items keep the first notes answer in `post_notes` and never ask again; remote posts are
/// cached in memory for the session. A post known to have no notes (`has_notes` false) is never
/// asked about. Favoriting a post or adding it to an album captures its notes when it is known to
/// have some.
class NotesService : public Service
{
    Q_OBJECT
public:
    explicit NotesService(Backend &backend);

    /// `{notes: [{id, x, y, width, height, body}]}` for a QML post map: a saved item when its
    /// `mediaRef` is an item ref, else the remote post `id` (a post key); `hasNotes` (bool) when
    /// known. For another booru's copy of a saved file these are the saved item's notes.
    /// For an item purged meanwhile they are those of the remote post `id`.
    /// None, and none stored, while the post's booru can't be asked (switched off, or another
    /// booru than Gelbooru in a safe workspace).
    /// Upstream failures come back as SourceService::failureFor does. In a safe workspace a post
    /// that is not General (or a remote post it was never shown) is NOT_FOUND.
    void notes(const QJsonObject &post, Reply reply);

    /// What a search said about the post's notes, by post key. Thread-safe; bounded (oldest
    /// forgotten first).
    void rememberHasNotes(const QString &postKey, bool hasNotes);
    std::optional<bool> knownHasNotes(const QString &postKey) const;

    static constexpr int kCapacity = 50'000;

private:
    struct Fetched {
        bool ok = false;
        QJsonArray notes;
        UpstreamResult upstream;
        QString booruName; ///< for SourceService::failureFor
    };
    using FetchDone = std::function<void(const Fetched &)>;

    /// The client of the post's booru; null when it has none or can't be asked now (switched off,
    /// or another booru than Gelbooru in a safe workspace).
    GelbooruClient *clientFor(const QString &postKey) const;
    /// One upstream request per post key at a time; later callers join it. Call only with a
    /// client for the key's booru (Reason::Unavailable otherwise).
    void fetch(const QString &postKey, FetchDone done);
    /// `shownId`: the asked post's id (a post key or item id), which `hasNotes` belongs to.
    void savedNotes(const QString &itemId, const QString &shownId, std::optional<bool> hasNotes,
                    Reply reply);
    void store(const QString &itemId, const QJsonArray &notes);
    void capture(const QString &itemId);

    QHash<QString, QJsonArray> m_cache; ///< Remote posts, by post key.
    QHash<QString, QList<FetchDone>> m_pending;

    mutable QMutex m_mutex;
    QHash<QString, bool> m_hasNotes;
    std::deque<QString> m_order;
};

} // namespace panbooru::backend
