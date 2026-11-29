#pragma once

#include "backend/backend.h"
#include "backend/source/gelbooruclient.h"
#include "backend/source/datewalk.h"
#include "backend/source/gelboorunormalize.h"

#include <QHash>
#include <functional>
#include <optional>

namespace panbooru::backend
{

class GelbooruFetcher;

/// Gelbooru source: search, tags, autocomplete, date bounds, post by id, and the credential
/// settings routes (docs/NATIVE-PLAN.md sections 6, N3, N4).
///
/// Routes (legacy paths and shapes, see docs/api/source and docs/api/settings):
///   POST /api/source/gelbooru/search | date-bounds | tags | autocomplete
///   GET  /api/source/gelbooru/posts/:id
///   GET  /api/source/gelbooru/status         rate-limit state (new)
///   GET/POST/DELETE /api/settings/gelbooru   POST /api/settings/gelbooru/validate
///
/// Posts get `mediaRef` = MediaRef::item(itemId) when `(gelbooru, id)` is already a saved item,
/// otherwise MediaRef::remote(fileUrl). They also carry `previewRef` and `sampleRef` (remote refs
/// for the upstream thumbnail and mid-size sample, absent when the post has none) so the media
/// service can pick the cheapest source per recipe.
class SourceService : public Service
{
    Q_OBJECT
public:
    explicit SourceService(Backend &backend);
    void registerRoutes(Router &router) override;

    struct PostResult {
        enum class Status { Ok, NotFound, Failed } status = Status::Failed;
        gelbooru::Post post; ///< Includes the upstream URLs (backend-internal).
        UpstreamResult upstream;
    };
    /// Typed access for other services (e.g. saving a post): fetches one post by id.
    void fetchPost(const QString &id, QObject *context, std::function<void(PostResult)> done);

    /// Tag metadata for `names`, from the `source_tags` cache (24 h) or upstream.
    struct TagsResult {
        bool ok = false;
        QList<gelbooru::Tag> tags;
        UpstreamResult upstream;
    };
    void lookupTags(const QStringList &names, QObject *context, std::function<void(TagsResult)> done);

    GelbooruClient &client() { return m_client; }
    GelbooruFetcher *gelbooruFetcher() const;

private:
    struct Window {
        std::optional<qint64> fromId;
        std::optional<qint64> toId;
    };

    void search(const Request &request, Reply reply);
    void dateBounds(const Request &request, Reply reply);
    void postById(const Request &request, Reply reply);
    void tags(const Request &request, Reply reply);
    void autocomplete(const Request &request, Reply reply);
    void status(const Request &request, Reply reply);
    void getSettings(const Request &request, Reply reply);
    void saveSettings(const Request &request, Reply reply);
    void validateSettings(const Request &request, Reply reply);
    void clearSettings(const Request &request, Reply reply);

    /// Post JSON array with `mediaRef` (and preview/sample refs) filled in.
    /// Adds media refs, remembers every post's rating in `Backend::ratings()` and, in a safe
    /// workspace, drops posts that are not General (docs/SAFE-MODE-PLAN.md).
    void annotate(const QList<gelbooru::Post> &posts, std::function<void(QJsonArray)> done);
    static Result failureFor(const UpstreamResult &upstream);
    QJsonObject settingsJson() const;

    GelbooruClient m_client;
    QHash<qint64, qint64> m_resolved; ///< Resolved instants: ids never move once assigned.
    std::optional<DatePost> m_newest;
    qint64 m_newestAt = 0;
};

} // namespace panbooru::backend
