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

/// Gelbooru notes (translations) for the viewer
/// (docs/superpowers/specs/2026-12-13-post-notes-design.md).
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
    /// `mediaRef` is an item ref, else the remote post `id`; `hasNotes` (bool) when known.
    /// Upstream failures come back as SourceService::failureFor does. In a safe workspace a post
    /// that is not General (or a remote post it was never shown) is NOT_FOUND.
    void notes(const QJsonObject &post, Reply reply);

    /// What a search said about the post's notes. Thread-safe; bounded (oldest forgotten first).
    void rememberHasNotes(const QString &remoteId, bool hasNotes);
    std::optional<bool> knownHasNotes(const QString &remoteId) const;

    static constexpr int kCapacity = 50'000;

private:
    struct Fetched {
        bool ok = false;
        QJsonArray notes;
        UpstreamResult upstream;
    };
    using FetchDone = std::function<void(const Fetched &)>;

    /// One upstream request per remote id at a time; later callers join it.
    void fetch(const QString &remoteId, FetchDone done);
    void savedNotes(const QString &itemId, std::optional<bool> hasNotes, Reply reply);
    void store(const QString &itemId, const QJsonArray &notes);
    void capture(const QString &itemId);

    GelbooruClient m_client;
    QHash<QString, QJsonArray> m_cache; ///< Remote posts, by remote id.
    QHash<QString, QList<FetchDone>> m_pending;

    mutable QMutex m_mutex;
    QHash<QString, bool> m_hasNotes;
    std::deque<QString> m_order;
};

} // namespace panbooru::backend
