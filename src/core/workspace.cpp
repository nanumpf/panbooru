#include "core/workspace.h"

#include <cmath>

#include "core/posteddate.h" // isCivilDate
#include "core/postkey.h"

namespace panbooru::core
{

namespace
{

bool isNumber(const QJsonValue &value)
{
    return value.isDouble() && std::isfinite(value.toDouble());
}

bool isInteger(const QJsonValue &value)
{
    return isNumber(value) && std::floor(value.toDouble()) == value.toDouble();
}

/// A positive whole number.
bool isCount(const QJsonValue &value)
{
    return isInteger(value) && value.toDouble() > 0;
}

bool isId(const QJsonValue &value)
{
    return isInteger(value) && value.toDouble() >= 0;
}

double scrollFrom(const QJsonValue &value)
{
    return isNumber(value) ? value.toDouble() : 0;
}

std::optional<ScrollAnchor> anchorFrom(const QJsonValue &value)
{
    if (!value.isObject() || !value.toObject().value("id").isString())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    return ScrollAnchor{object.value("id").toString(), scrollFrom(object.value("offset"))};
}

bool stringArray(const QJsonValue &value)
{
    if (!value.isArray())
        return false;
    for (const QJsonValue &item : value.toArray())
        if (!item.isString())
            return false;
    return true;
}

QStringList strings(const QJsonValue &value)
{
    QStringList list;
    for (const QJsonValue &item : value.toArray())
        list.append(item.toString());
    return list;
}

std::optional<AppliedView> appliedFrom(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    if (!object.value("query").isString() || !object.value("sort").isString())
        return std::nullopt;
    if (!stringArray(object.value("rating")) || !stringArray(object.value("media")))
        return std::nullopt;
    AppliedView applied;
    applied.query = object.value("query").toString();
    applied.rating = strings(object.value("rating"));
    applied.media = strings(object.value("media"));
    applied.sort = object.value("sort").toString();
    if (isNumber(object.value("seed")))
        applied.seed = object.value("seed").toDouble();
    if (object.value("postedFrom").isString() && isCivilDate(object.value("postedFrom").toString()))
        applied.postedFrom = object.value("postedFrom").toString();
    if (object.value("postedTo").isString() && isCivilDate(object.value("postedTo").toString()))
        applied.postedTo = object.value("postedTo").toString();
    if (isId(object.value("fromId")))
        applied.fromId = qint64(object.value("fromId").toDouble());
    if (isId(object.value("toId")))
        applied.toId = qint64(object.value("toId").toDouble());
    // Native (tag blacklist): checkpoints written before it read as an empty list.
    applied.blacklist = blacklistFromJson(object.value("blacklist"));
    applied.blacklistOff = object.value("blacklistOff").toBool();
    return applied;
}

std::optional<QJsonObject> postFrom(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject post = value.toObject();
    if (!post.value("id").isString() || !post.value("mediaRef").isString())
        return std::nullopt;
    if (!post.value("width").isDouble() || !post.value("height").isDouble())
        return std::nullopt;
    if (!stringArray(post.value("tags")))
        return std::nullopt;
    QJsonObject out{{"id", post.value("id")},
                    {"width", post.value("width")},
                    {"height", post.value("height")},
                    {"tags", post.value("tags")},
                    {"mediaRef", post.value("mediaRef")}};
    if (post.value("rating").isString())
        out.insert("rating", post.value("rating"));
    if (isNumber(post.value("score")))
        out.insert("score", post.value("score"));
    if (isNumber(post.value("fileSize")) && post.value("fileSize").toDouble() >= 0)
        out.insert("fileSize", post.value("fileSize"));
    if (isNumber(post.value("postedAt")))
        out.insert("postedAt", post.value("postedAt"));
    const QString kind = post.value("kind").toString();
    if (kind == QLatin1String("image") || kind == QLatin1String("video"))
        out.insert("kind", kind);
    if (post.value("mediaType").isString())
        out.insert("mediaType", post.value("mediaType"));
    // Native-only (not in the TypeScript original): Gelbooru's own preview and sample files.
    // Without them a restored tile would render its thumbnail from the full-size original.
    for (const char *key : {"previewRef", "sampleRef"})
        if (post.value(QLatin1String(key)).isString())
            out.insert(QLatin1String(key), post.value(QLatin1String(key)));
    // Multi-Booru feed: the file's md5, the copy actions use and every known copy.
    for (const char *key : {"md5", "actId"})
        if (post.value(QLatin1String(key)).isString())
            out.insert(QLatin1String(key), post.value(QLatin1String(key)));
    if (post.value("copies").isArray())
        out.insert("copies", post.value("copies"));
    return out;
}

QJsonArray postsFrom(const QJsonValue &value)
{
    QJsonArray out;
    if (!value.isArray())
        return out;
    for (const QJsonValue &item : value.toArray())
        if (auto post = postFrom(item))
            out.append(*post);
    return out;
}

std::optional<CheckpointView> viewFrom(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    if (!object.value("id").isString() || !object.value("query").isString())
        return std::nullopt;
    CheckpointView view;
    const auto applied = appliedFrom(object.value("applied"));
    view.id = object.value("id").toString();
    view.query = object.value("query").toString();
    view.sort = object.value("sort").isString()
                    ? object.value("sort").toString()
                    : (applied ? applied->sort : QStringLiteral("Newest"));
    view.posts = postsFrom(object.value("posts"));
    if (object.value("postId").isString())
        view.postId = object.value("postId").toString();
    view.mode = object.value("mode").toString() == QLatin1String("viewer") ? ViewMode::Viewer
                                                                           : ViewMode::Gallery;
    view.scroll = scrollFrom(object.value("scroll"));
    view.scrollAnchor = anchorFrom(object.value("scrollAnchor"));
    if (isCount(object.value("furthest")))
        view.furthest = qint64(object.value("furthest").toDouble());
    if (isCount(object.value("total")))
        view.total = qint64(object.value("total").toDouble());
    if (const QString lastViewed = object.value("lastViewedId").toString(); !lastViewed.isEmpty())
        view.lastViewedId = lastViewed;
    view.applied = applied;
    // Native: the view's booru; a missing, unreadable or "gelbooru" one is Gelbooru (empty).
    view.booru = storedBooru(object.value("booru").toString());
    // Native: Multi-Booru state; missing in checkpoints from before it (off, nothing left out).
    view.multi = object.value("multi").toBool();
    view.leftOut = leftOutFromJson(object.value("leftOut"));
    return view;
}

std::optional<TemporaryAlbumEntry> albumFrom(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    if (!object.value("id").isString() || object.value("id").toString().isEmpty())
        return std::nullopt;
    TemporaryAlbumEntry album;
    album.id = object.value("id").toString();
    album.query = object.value("query").isString() ? object.value("query").toString() : QString();
    album.sort = object.value("sort").isString() ? object.value("sort").toString()
                                                 : QStringLiteral("Newest");
    album.scroll = scrollFrom(object.value("scroll"));
    album.scrollAnchor = anchorFrom(object.value("scrollAnchor"));
    if (object.value("postId").isString())
        album.postId = object.value("postId").toString();
    album.mode = object.value("mode").toString() == QLatin1String("viewer") ? ViewMode::Viewer
                                                                            : ViewMode::Gallery;
    return album;
}

std::optional<ClosedCheckpoint> closedFrom(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    const QString kind = object.value("kind").toString();
    ClosedCheckpoint entry;
    if (kind == QLatin1String("view")) {
        auto view = viewFrom(object.value("view"));
        if (!view)
            return std::nullopt;
        entry.kind = ClosedCheckpoint::Kind::View;
        entry.view = *view;
        return entry;
    }
    if (kind != QLatin1String("album"))
        return std::nullopt;
    auto album = albumFrom(value);
    if (!album)
        return std::nullopt;
    entry.kind = ClosedCheckpoint::Kind::Album;
    entry.album = *album;
    return entry;
}

QJsonValue optionalString(const std::optional<QString> &value)
{
    return value ? QJsonValue(*value) : QJsonValue();
}

QJsonValue anchorJson(const std::optional<ScrollAnchor> &anchor)
{
    return anchor ? QJsonValue(QJsonObject{{"id", anchor->id}, {"offset", anchor->offset}})
                  : QJsonValue();
}

/// `toCheckpointView` keeps a narrower set of post fields than the sanitizer accepts.
QJsonObject persistedPost(const QJsonObject &post)
{
    QJsonObject out;
    for (const char *key : {"id", "width", "height", "tags", "mediaRef"})
        if (post.contains(QLatin1String(key)))
            out.insert(QLatin1String(key), post.value(QLatin1String(key)));
    const auto truthyString = [&](const char *key) {
        const QJsonValue value = post.value(QLatin1String(key));
        if (value.isString() && !value.toString().isEmpty())
            out.insert(QLatin1String(key), value);
    };
    truthyString("rating");
    if (isNumber(post.value("score")))
        out.insert("score", post.value("score"));
    if (isNumber(post.value("fileSize")) && post.value("fileSize").toDouble() >= 0)
        out.insert("fileSize", post.value("fileSize"));
    if (isNumber(post.value("postedAt")))
        out.insert("postedAt", post.value("postedAt"));
    truthyString("kind");
    truthyString("mediaType");
    truthyString("previewRef"); // native-only, see postFrom
    truthyString("sampleRef");
    truthyString("md5");
    truthyString("actId");
    if (post.value("copies").isArray())
        out.insert("copies", post.value("copies"));
    return out;
}

} // namespace

WorkspaceCheckpoint sanitizeCheckpoint(const QJsonObject &draft)
{
    WorkspaceCheckpoint checkpoint;
    for (const QJsonValue &item : draft.value("views").toArray())
        if (auto view = viewFrom(item))
            checkpoint.views.append(*view);
    const QString activeId = draft.value("activeId").toString();
    bool found = false;
    for (const CheckpointView &view : checkpoint.views)
        found = found || view.id == activeId;
    checkpoint.activeId =
        draft.value("activeId").isString() && found
            ? activeId
            : (checkpoint.views.isEmpty() ? QString() : checkpoint.views.first().id);
    for (const QJsonValue &item : draft.value("temporaryAlbums").toArray())
        if (auto album = albumFrom(item))
            checkpoint.temporaryAlbums.append(*album);
    for (const QJsonValue &item : draft.value("closed").toArray()) {
        if (auto entry = closedFrom(item))
            checkpoint.closed.append(*entry);
    }
    while (checkpoint.closed.size() > kClosedLimit)
        checkpoint.closed.removeLast();
    return checkpoint;
}

std::optional<WorkspaceCheckpoint> parseCheckpoint(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonObject object = value.toObject();
    QJsonObject draft{{"views", object.value("views").isArray() ? object.value("views")
                                                                : QJsonValue(QJsonArray())},
                      {"activeId", object.value("activeId")},
                      {"temporaryAlbums", object.value("temporaryAlbums").isArray()
                                              ? object.value("temporaryAlbums")
                                              : QJsonValue(QJsonArray())},
                      {"closed", object.value("closed").isArray() ? object.value("closed")
                                                                  : QJsonValue(QJsonArray())}};
    return sanitizeCheckpoint(draft);
}

std::optional<WorkspaceCheckpoint> readCheckpoint(const QJsonValue &value)
{
    if (!value.isObject())
        return std::nullopt;
    const QJsonValue version = value.toObject().value("version");
    if (!version.isDouble() || version.toDouble() != kCheckpointVersion)
        return std::nullopt;
    return sanitizeCheckpoint(value.toObject());
}

QJsonObject checkpointViewToJson(const CheckpointView &view)
{
    QJsonObject object = viewToJson(view);
    object.insert("sort", view.sort);
    return object;
}

QJsonObject temporaryAlbumToJson(const TemporaryAlbumEntry &album)
{
    return {{"id", album.id},
            {"query", album.query},
            {"sort", album.sort},
            {"scroll", album.scroll},
            {"scrollAnchor", anchorJson(album.scrollAnchor)},
            {"postId", optionalString(album.postId)},
            {"mode", viewModeName(album.mode)}};
}

QJsonObject checkpointToJson(const WorkspaceCheckpoint &checkpoint)
{
    QJsonArray views;
    for (const CheckpointView &view : checkpoint.views)
        views.append(checkpointViewToJson(view));
    QJsonArray albums;
    for (const TemporaryAlbumEntry &album : checkpoint.temporaryAlbums)
        albums.append(temporaryAlbumToJson(album));
    QJsonArray closed;
    for (const ClosedCheckpoint &entry : checkpoint.closed) {
        if (entry.kind == ClosedCheckpoint::Kind::View) {
            closed.append(
                QJsonObject{{"kind", "view"}, {"view", checkpointViewToJson(entry.view)}});
        } else {
            QJsonObject object = temporaryAlbumToJson(entry.album);
            object.insert("kind", "album");
            closed.append(object);
        }
    }
    return {{"version", checkpoint.version},
            {"views", views},
            {"activeId", checkpoint.activeId},
            {"temporaryAlbums", albums},
            {"closed", closed}};
}

WorkspaceCheckpoint emptyCheckpoint()
{
    return sanitizeCheckpoint({});
}

bool checkpointHasContent(const WorkspaceCheckpoint &checkpoint)
{
    return !checkpoint.views.isEmpty() || !checkpoint.temporaryAlbums.isEmpty() ||
           !checkpoint.closed.isEmpty();
}

CheckpointView toCheckpointView(const ExplorationView &view)
{
    CheckpointView out;
    out.id = view.id;
    out.query = view.query;
    out.sort = view.applied ? view.applied->sort : QStringLiteral("Newest");
    for (const QJsonValue &post : view.posts)
        out.posts.append(persistedPost(post.toObject()));
    out.postId = view.postId;
    out.mode = view.mode;
    out.scroll = view.scroll;
    out.scrollAnchor = view.scrollAnchor;
    if (view.furthest && *view.furthest > 0)
        out.furthest = view.furthest;
    if (view.total && *view.total > 0)
        out.total = view.total;
    out.lastViewedId = view.lastViewedId;
    out.applied = view.applied;
    out.booru = storedBooru(view.booru);
    out.multi = view.multi;
    out.leftOut = view.leftOut;
    return out;
}

QJsonObject checkpointFromViews(const QList<ExplorationView> &views, const QString &activeId)
{
    QJsonArray array;
    for (const ExplorationView &view : views)
        array.append(checkpointViewToJson(toCheckpointView(view)));
    return {{"views", array}, {"activeId", activeId}};
}

QList<ExplorationView> explorationViews(const QList<CheckpointView> &views)
{
    QList<ExplorationView> out;
    for (const CheckpointView &view : views) {
        ExplorationView item = view;
        if (item.furthest && *item.furthest <= 0)
            item.furthest.reset();
        out.append(item);
    }
    return out;
}

WorkspaceCheckpoint patchCheckpoint(const std::optional<WorkspaceCheckpoint> &current,
                                    const QJsonObject &patch)
{
    const QJsonObject base = current ? checkpointToJson(*current) : QJsonObject();
    const auto pick = [&](const char *key, const QJsonValue &fallback) {
        const QJsonValue value = patch.value(QLatin1String(key));
        if (!value.isUndefined() && !value.isNull())
            return value;
        const QJsonValue held = base.value(QLatin1String(key));
        return held.isUndefined() ? fallback : held;
    };
    return sanitizeCheckpoint({{"views", pick("views", QJsonArray())},
                               {"activeId", pick("activeId", QString())},
                               {"temporaryAlbums", pick("temporaryAlbums", QJsonArray())},
                               {"closed", pick("closed", QJsonArray())}});
}

TemporaryAlbumEntry blankAlbum(const QString &id)
{
    TemporaryAlbumEntry album;
    album.id = id;
    return album;
}

WorkspaceCheckpoint retainTemporaryAlbums(const std::optional<WorkspaceCheckpoint> &current,
                                          const QStringList &ids)
{
    QJsonArray albums;
    for (const QString &id : ids) {
        const auto previous = temporaryAlbum(current, id);
        albums.append(temporaryAlbumToJson(previous ? *previous : blankAlbum(id)));
    }
    return patchCheckpoint(current, {{"temporaryAlbums", albums}});
}

std::optional<TemporaryAlbumEntry> temporaryAlbum(const std::optional<WorkspaceCheckpoint> &current,
                                                  const QString &id)
{
    if (!current)
        return std::nullopt;
    for (const TemporaryAlbumEntry &album : current->temporaryAlbums)
        if (album.id == id)
            return album;
    return std::nullopt;
}

QString workspaceNameFor(const WorkspaceCheckpoint &checkpoint)
{
    for (const CheckpointView &view : checkpoint.views) {
        if (view.id != checkpoint.activeId)
            continue;
        const QString query = (view.applied ? view.applied->query : view.query).trimmed();
        return query.isEmpty() ? QStringLiteral("Workspace") : query.left(80);
    }
    return QStringLiteral("Workspace");
}

QString defaultWorkspaceName(const QStringList &takenNames)
{
    QStringList taken;
    for (const QString &name : takenNames)
        taken.append(name.toLower());
    if (!taken.contains(QLatin1String("workspace")))
        return QStringLiteral("Workspace");
    for (int n = 2;; ++n)
        if (!taken.contains(QStringLiteral("workspace %1").arg(n)))
            return QStringLiteral("Workspace %1").arg(n);
}

} // namespace panbooru::core
