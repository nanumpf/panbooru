#include "notesservice.h"

#include "backend/library/notesstore.h"
#include "backend/library/safesql.h"
#include "backend/log.h"
#include "backend/media/mediaref.h"
#include "backend/source/gelboorunotes.h"
#include "backend/source/sourceservice.h"
#include "core/postkey.h"

#include <QDateTime>
#include <memory>

namespace panbooru::backend
{

namespace
{
Result notesResult(const QJsonArray &notes)
{
    return Result::success(QJsonObject{{QStringLiteral("notes"), notes}});
}
} // namespace

NotesService::NotesService(Backend &backend) : Service(backend)
{
    connect(&backend, &Backend::delta, this, [this](const LibraryDelta &d) {
        if (d.kind == LibraryDelta::Kind::FavoriteAdded || d.kind == LibraryDelta::Kind::AlbumItemAdded)
            capture(d.itemId);
    });
}

void NotesService::rememberHasNotes(const QString &remoteId, bool hasNotes)
{
    if (remoteId.isEmpty())
        return;
    QMutexLocker lock(&m_mutex);
    if (!m_hasNotes.contains(remoteId)) {
        m_order.push_back(remoteId);
        while (m_order.size() > size_t(kCapacity)) {
            m_hasNotes.remove(m_order.front());
            m_order.pop_front();
        }
    }
    m_hasNotes.insert(remoteId, hasNotes);
}

GelbooruClient *NotesService::clientFor(const QString &postKey) const
{
    auto *source = backend().service<SourceService>();
    const QString booru = core::PostKey::parse(postKey).booru;
    // `clientFor` alone doesn't know that a safe workspace asks no booru but Gelbooru.
    if (!source || !source->unusableReason(booru, backend().safeMode()).isEmpty())
        return nullptr;
    return source->clientFor(booru);
}

std::optional<bool> NotesService::knownHasNotes(const QString &remoteId) const
{
    QMutexLocker lock(&m_mutex);
    const auto it = m_hasNotes.constFind(remoteId);
    if (it == m_hasNotes.constEnd())
        return std::nullopt;
    return *it;
}

void NotesService::notes(const QJsonObject &post, Reply reply)
{
    std::optional<bool> hasNotes;
    if (post.value(QStringLiteral("hasNotes")).isBool())
        hasNotes = post.value(QStringLiteral("hasNotes")).toBool();

    const QJsonValue idValue = post.value(QStringLiteral("id"));
    const QString remoteId =
        idValue.isDouble() ? QString::number(qint64(idValue.toDouble())) : idValue.toString();
    const MediaRef ref = MediaRef::parse(post.value(QStringLiteral("mediaRef")).toString());
    if (ref.kind == MediaRef::Kind::Item) {
        savedNotes(ref.itemId, remoteId, hasNotes, std::move(reply));
        return;
    }

    if (remoteId.isEmpty()) {
        reply(Result::badRequest(QStringLiteral("The post has no id")));
        return;
    }
    // A safe workspace sees notes only of posts it was shown as General.
    if (backend().safeMode() && !backend().ratings().isSafePost(remoteId)) {
        reply(Result::notFound());
        return;
    }
    if (!hasNotes)
        hasNotes = knownHasNotes(remoteId);
    if (hasNotes == false || !clientFor(remoteId)) {
        reply(notesResult({}));
        return;
    }
    if (const auto it = m_cache.constFind(remoteId); it != m_cache.constEnd()) {
        reply(notesResult(*it));
        return;
    }
    fetch(remoteId, [this, remoteId, reply](const Fetched &f) {
        if (!f.ok) {
            reply(SourceService::failureFor(f.upstream, f.booruName));
            return;
        }
        m_cache.insert(remoteId, f.notes);
        reply(notesResult(f.notes));
    });
}

void NotesService::savedNotes(const QString &itemId, const QString &shownId,
                              std::optional<bool> hasNotes, Reply reply)
{
    struct Row {
        std::optional<QJsonArray> stored;
        QString remoteId;
        bool hidden = false;
    };
    auto row = std::make_shared<Row>();
    const bool safe = backend().safeMode();
    backend().db().run(
        [itemId, row, safe](QSqlDatabase &db) {
            row->remoteId = library::postKeyOfItem(db, itemId);
            if (row->remoteId.isEmpty())
                return;
            if (safe && !library::isSafeItem(db, itemId)) {
                row->hidden = true;
                return;
            }
            row->stored = library::storedNotes(db, itemId);
        },
        this,
        [this, itemId, shownId, hasNotes, row, reply] {
            if (row->hidden) {
                reply(Result::notFound());
                return;
            }
            if (row->stored) {
                reply(notesResult(*row->stored));
                return;
            }
            if (row->remoteId.isEmpty()) {
                // Purged since the post was shown: the notes of the post itself.
                QJsonObject post{{QStringLiteral("id"), shownId}};
                if (hasNotes)
                    post.insert(QStringLiteral("hasNotes"), *hasNotes);
                if (shownId.isEmpty() || shownId == itemId)
                    reply(Result::notFound());
                else
                    notes(post, reply);
                return;
            }
            if (!clientFor(row->remoteId)) {
                // Its booru is gone or off, or not asked in a safe workspace: no notes for now,
                // and none stored.
                reply(notesResult({}));
                return;
            }
            // The shown post may be another booru's copy of the file, whose `hasNotes` says nothing
            // about the saved post's own notes.
            const bool own = shownId == itemId || shownId == row->remoteId;
            const std::optional<bool> known =
                own && hasNotes ? hasNotes : knownHasNotes(row->remoteId);
            if (known == false) {
                store(itemId, {});
                reply(notesResult({}));
                return;
            }
            fetch(row->remoteId, [this, itemId, reply](const Fetched &f) {
                if (!f.ok) {
                    reply(SourceService::failureFor(f.upstream, f.booruName));
                    return;
                }
                store(itemId, f.notes);
                reply(notesResult(f.notes));
            });
        });
}

void NotesService::capture(const QString &itemId)
{
    struct Row {
        bool stored = false;
        QString remoteId;
    };
    auto row = std::make_shared<Row>();
    backend().db().run(
        [itemId, row](QSqlDatabase &db) {
            row->stored = library::storedNotes(db, itemId).has_value();
            row->remoteId = library::postKeyOfItem(db, itemId);
        },
        this,
        [this, itemId, row] {
            if (row->stored || row->remoteId.isEmpty() || !clientFor(row->remoteId))
                return;
            const std::optional<bool> known = knownHasNotes(row->remoteId);
            if (!known) // Unknown (an import, an old save): the first view asks.
                return;
            if (!*known) {
                store(itemId, {});
                return;
            }
            fetch(row->remoteId, [this, itemId](const Fetched &f) {
                if (f.ok)
                    store(itemId, f.notes);
                else
                    qCDebug(lcApi) << "notes capture failed for item" << itemId;
            });
        });
}

void NotesService::fetch(const QString &remoteId, FetchDone done)
{
    GelbooruClient *client = clientFor(remoteId);
    if (!client) {
        Fetched f;
        f.upstream.reason = UpstreamResult::Reason::Unavailable;
        done(f);
        return;
    }
    auto it = m_pending.find(remoteId);
    if (it != m_pending.end()) {
        it->append(std::move(done));
        return;
    }
    m_pending.insert(remoteId, {std::move(done)});
    client->requestXml(
        {{QStringLiteral("s"), QStringLiteral("note")},
         {QStringLiteral("q"), QStringLiteral("index")},
         {QStringLiteral("post_id"), core::PostKey::parse(remoteId).id}},
        this, [this, remoteId, name = client->profile().name](UpstreamResult upstream) {
            Fetched f;
            f.upstream = upstream;
            f.booruName = name;
            if (upstream.ok) {
                if (const auto parsed = gelbooru::parseNotesXml(upstream.raw)) {
                    f.ok = true;
                    f.notes = gelbooru::notesToJson(*parsed);
                } else {
                    f.upstream.ok = false;
                    f.upstream.reason = UpstreamResult::Reason::Invalid;
                }
            }
            const QList<FetchDone> waiting = m_pending.take(remoteId);
            for (const FetchDone &d : waiting)
                d(f);
        });
}

void NotesService::store(const QString &itemId, const QJsonArray &notes)
{
    if (backend().inMaintenance())
        return; // A backup or restore runs; the next view asks again.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    backend().db().run([itemId, notes, now](QSqlDatabase &db) {
        library::storeNotes(db, itemId, notes, now);
    });
}

} // namespace panbooru::backend
