#include "exportservice.h"

#include "backend/jobs/originalstore.h"
#include "backend/jobs/zipwriter.h"
#include "backend/library/album.h"
#include "backend/library/collectioninput.h"
#include "backend/library/safesql.h"
#include "backend/library/search.h"
#include "core/collectionsort.h"
#include "core/posteddate.h"
#include "core/postkey.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>
#include <memory>

namespace panbooru::backend
{

namespace
{
struct Row {
    QString itemId, source, remoteId, snapshot, state, path, hash, mime;
    qint64 savedAt = 0, byteSize = 0;
    bool favorite = false;
    QStringList albums;
};

struct Plan {
    bool ok = false;
    QString code = QStringLiteral("BAD_REQUEST");
    QString message = QStringLiteral("Export selection is invalid");
    QList<Row> rows;
};

constexpr const char *kSelect =
    "select si.id, si.source, si.remote_id, si.saved_at, ps.snapshot, mo.state, mo.relative_path, "
    "mo.content_hash, mo.mime, mo.byte_size from saved_items si "
    "join post_snapshots ps on ps.id = si.snapshot_id "
    "left join media_objects mo on mo.id = si.media_id ";

Row readRow(QSqlQuery &q)
{
    Row r;
    r.itemId = q.value(0).toString();
    r.source = q.value(1).toString();
    r.remoteId = q.value(2).toString();
    r.savedAt = q.value(3).toLongLong();
    r.snapshot = q.value(4).toString();
    r.state = q.value(5).toString();
    r.path = q.value(6).toString();
    r.hash = q.value(7).toString();
    r.mime = q.value(8).toString();
    r.byteSize = q.value(9).toLongLong();
    return r;
}

bool isReady(const Row &r, const QString &root)
{
    return r.state == QLatin1String("ready") && !r.path.isEmpty() &&
           !r.path.contains(QLatin1String("..")) && !r.path.startsWith(QLatin1Char('/')) &&
           QFileInfo::exists(root + QLatin1Char('/') + r.path);
}

void fillMembership(QSqlDatabase &conn, Row &r, bool safe)
{
    QSqlQuery f(conn);
    f.prepare(QStringLiteral("select 1 from favorites where item_id = ?"));
    f.addBindValue(r.itemId);
    r.favorite = f.exec() && f.next();
    QSqlQuery a(conn);
    a.prepare(QStringLiteral("select albums.name from album_items join albums on albums.id = "
                             "album_items.album_id where album_items.item_id = ?") +
              (safe ? QStringLiteral(" and albums.show_in_safe_mode = 1") : QString()) +
              QStringLiteral(" order by albums.name"));
    a.addBindValue(r.itemId);
    if (a.exec())
        while (a.next())
            r.albums.append(a.value(0).toString());
}

/// The local search a Favorites or album descriptor stands for: the view's query, ratings, media,
/// sort and posted dates, minus `excludedIds`. Not filtered by the tag blacklist (exports act on
/// what the owner selected, docs/features/tag-blacklist.md). Nullopt with `message` set when the
/// descriptor is invalid.
std::optional<library::SearchSpec> localSearch(const QJsonObject &body, bool safe, QString *message)
{
    // The view's sorts ("Date added", ...) are not the Gelbooru ones readAppliedSearch checks.
    QJsonObject filters = body;
    filters.remove(QStringLiteral("sort"));
    if (!filters.contains(QStringLiteral("query")))
        filters.insert(QStringLiteral("query"), QString());
    const collection::AppliedParse parsed = collection::readAppliedSearch(filters);
    if (!parsed.ok) {
        *message = parsed.message;
        return std::nullopt;
    }
    const collection::AppliedSearch &applied = parsed.applied;
    library::SearchSpec spec;
    if (body.value("source").toString() == QLatin1String("album")) {
        spec.scope = library::SearchSpec::Scope::Album;
        spec.albumId = body.value("sourceAlbumId").toString();
    }
    spec.query = applied.query;
    for (const QString &r : applied.rating)
        spec.ratings.append(r.toLower());
    spec.media = applied.media;
    spec.sort = core::collectionSort(body.value("sort").toString());
    spec.seed = qint64(body.value("seed").toDouble());
    const QString zone = core::validTimeZone(body.value("timeZone").toString());
    if (!applied.postedFrom.isEmpty())
        spec.postedFromMs = core::zonedDayStartMs(applied.postedFrom, zone);
    if (!applied.postedTo.isEmpty())
        spec.postedToMs = core::zonedDayStartMs(applied.postedTo, zone, true);
    for (const QJsonValue &v : body.value("excludedIds").toArray())
        spec.excludeIds.append(v.toString());
    spec.safeOnly = safe;
    return spec;
}

/// `safe`: the request arrived in a safe workspace (docs/SAFE-MODE-PLAN.md). Then only items rated
/// General are resolved (a whole query through the filter, explicit ids by dropping the others),
/// an album not marked "Show in safe mode" reads as not found, and manifests name visible albums
/// only. The resolved rows are fixed here, when the export starts. `md5s`: the file md5 the
/// source service knows of each post key among the ids.
Plan gather(QSqlDatabase &conn, const QJsonObject &body, const QString &root, bool safe,
            const QHash<QString, QString> &md5s)
{
    Plan plan;
    QStringList ids;
    if (body.value("itemIds").isArray()) {
        for (const QJsonValue &v : body.value("itemIds").toArray())
            if (v.isString() && !v.toString().isEmpty())
                ids.append(v.toString());
    } else if (body.contains("source")) {
        const QString source = body.value("source").toString();
        if (source != QLatin1String("favorites") && source != QLatin1String("album")) {
            plan.code = QStringLiteral("NOT_IMPLEMENTED");
            plan.message = QStringLiteral("Exporting a Gelbooru search is not supported; export by "
                                          "selecting items instead");
            return plan;
        }
        const auto spec = localSearch(body, safe, &plan.message);
        if (!spec)
            return plan;
        if (spec->scope == library::SearchSpec::Scope::Album &&
            !collection::albumExists(conn, spec->albumId, safe)) {
            plan.code = QStringLiteral("NOT_FOUND");
            plan.message = QStringLiteral("Album was not found");
            return plan;
        }
        for (const library::SavedRow &row : library::searchItems(conn, *spec).rows)
            ids.append(row.id);
    }
    ids.removeDuplicates();
    if (ids.isEmpty())
        return plan;
    if (ids.size() > ExportService::kMaxFiles) {
        plan.code = QStringLiteral("PAYLOAD_TOO_LARGE");
        plan.message = QStringLiteral("Selection has %1 files, over the limit of %2")
                           .arg(ids.size())
                           .arg(ExportService::kMaxFiles);
        return plan;
    }
    for (const QString &id : ids) {
        QSqlQuery q(conn);
        q.prepare(QString::fromLatin1(kSelect) + QStringLiteral("where si.id = ?"));
        q.addBindValue(id);
        QList<Row> found;
        if (q.exec() && q.next())
            found.append(readRow(q));
        if (safe && !found.isEmpty() && !library::isSafeItem(conn, found.first().itemId))
            continue; // an item the safe workspace does not see: left out, not reported
        if (found.isEmpty()) {
            // A post key: any saved copy of that post, preferring one with bytes, else the item
            // of the same file from another booru.
            const core::PostKey key = core::PostKey::parse(id);
            QSqlQuery r(conn);
            r.prepare(QString::fromLatin1(kSelect) +
                      QStringLiteral("where si.source = ? and si.remote_id = ?"));
            r.addBindValue(key.booru);
            r.addBindValue(key.id);
            if (r.exec())
                while (r.next())
                    found.append(readRow(r));
            r.finish();
            if (found.isEmpty() && !md5s.value(id).isEmpty()) {
                const QString item = library::itemsForPosts(conn, {{id, md5s.value(id)}}).value(id);
                r.prepare(QString::fromLatin1(kSelect) + QStringLiteral("where si.id = ?"));
                r.addBindValue(item);
                if (!item.isEmpty() && r.exec() && r.next())
                    found.append(readRow(r));
                r.finish();
            }
            if (safe) {
                const bool any = !found.isEmpty();
                found.removeIf([&](const Row &c) { return !library::isSafeItem(conn, c.itemId); });
                if (any && found.isEmpty())
                    continue;
            }
        }
        if (found.isEmpty()) {
            Row missing;
            missing.itemId = id;
            plan.rows.append(missing);
            continue;
        }
        Row pick = found.first();
        for (const Row &c : std::as_const(found))
            if (isReady(c, root)) {
                pick = c;
                break;
            }
        fillMembership(conn, pick, safe);
        plan.rows.append(pick);
    }
    if (safe && plan.rows.isEmpty())
        return plan; // every requested id was hidden: same answer as an empty selection
    plan.ok = true;
    return plan;
}

QString upstreamName(const QString &fileUrl)
{
    const QString name = QUrl(fileUrl).fileName();
    static const QRegularExpression ok(QStringLiteral("^[A-Za-z0-9._-]+$"));
    return ok.match(name).hasMatch() ? name : QString();
}

QString uniqueName(QSet<QString> &used, const QString &base)
{
    if (!used.contains(base)) {
        used.insert(base);
        return base;
    }
    const int dot = base.lastIndexOf(QLatin1Char('.'));
    const QString stem = dot > 0 ? base.left(dot) : base;
    const QString ext = dot > 0 ? base.mid(dot) : QString();
    for (int i = 2;; ++i) {
        const QString name = QStringLiteral("%1-%2%3").arg(stem).arg(i).arg(ext);
        if (!used.contains(name)) {
            used.insert(name);
            return name;
        }
    }
}

QString cleanLabel(const QString &s)
{
    QString out;
    for (const QChar c : s)
        if ((c.isLetterOrNumber() && c.unicode() < 128) || c == QLatin1Char('.') || c == QLatin1Char('_') ||
            c == QLatin1Char('-'))
            out.append(c);
    return out.isEmpty() ? QStringLiteral("original") : out;
}

QJsonObject manifestItem(const Row &r, bool ready)
{
    const QJsonObject snap = QJsonDocument::fromJson(r.snapshot.toUtf8()).object();
    QStringList tags;
    for (const QJsonValue &t : snap.value("tags").toArray())
        tags.append(t.toString());
    return QJsonObject{{"source", r.source},
                       {"remoteId", r.remoteId},
                       {"tags", QJsonArray::fromStringList(tags)},
                       {"rating", snap.value("rating").toString()},
                       {"width", snap.value("width").toInt()},
                       {"height", snap.value("height").toInt()},
                       {"byteSize", double(ready ? r.byteSize : 0)},
                       {"savedAt", double(r.savedAt)},
                       {"favorite", r.favorite},
                       {"albums", QJsonArray::fromStringList(r.albums)},
                       {"originalSha256", ready ? QJsonValue(r.hash) : QJsonValue(QJsonValue::Null)}};
}
} // namespace

ExportService::ExportService(Backend &backend) : Service(backend) {}

ExportService::~ExportService()
{
    stop();
}

void ExportService::stop()
{
    m_cancel = true;
    m_pool.waitForDone();
}

QString ExportService::defaultDirectory()
{
    const QString override = qEnvironmentVariable("PANBOORU_DOWNLOAD_DIR");
    if (!override.isEmpty())
        return override;
    const QString d = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return d.isEmpty() ? QDir::homePath() : d;
}

void ExportService::run(const QJsonObject &body, const QString &destination, QObject *context,
                        std::function<void(qint64, qint64)> progress,
                        std::function<void(const ExportOutcome &)> done,
                        std::function<bool()> shouldCancel)
{
    const QString root = backend().paths().root;
    const bool archive = body.value("archive").toBool();
    // Read when the request arrives: a workspace switch after this cannot widen the selection.
    const bool safe = backend().safeMode();
    auto plan = std::make_shared<Plan>();
    QHash<QString, QString> md5s;
    for (const QJsonValue &v : body.value("itemIds").toArray())
        if (const QString md5 = backend().postHashes().md5(v.toString()); !md5.isEmpty())
            md5s.insert(v.toString(), md5);
    // The worker posts to this service (stop() joins it before the service goes away) and the
    // posted call checks `context` on this thread: the context may be deleted while the worker
    // runs (a Download at quit).
    const QPointer<QObject> guard(context);
    auto post = [this, guard](std::function<void()> fn) {
        QMetaObject::invokeMethod(
            this,
            [guard, fn = std::move(fn)] {
                if (guard)
                    fn();
            },
            Qt::QueuedConnection);
    };
    auto cancelled = [this, shouldCancel] { return m_cancel || (shouldCancel && shouldCancel()); };
    backend().db().read(
        [=](QSqlDatabase &conn) { *plan = gather(conn, body, root, safe, md5s); }, context,
        [=, this] {
            auto finish = [=](ExportOutcome o) { done(o); };
            if (!plan->ok) {
                ExportOutcome o;
                o.code = plan->code;
                o.message = plan->message;
                finish(o);
                return;
            }
            m_pool.start([=] {
                ExportOutcome o;
                QSet<QString> used, seenHashes;
                struct Pick {
                    QString name, path;
                    qint64 size;
                };
                QList<Pick> picks;
                QJsonArray items, files;
                qint64 total = 0;
                for (const Row &r : std::as_const(plan->rows)) {
                    const bool ready = isReady(r, root);
                    if (!ready) {
                        const QString label = upstreamName(QJsonDocument::fromJson(r.snapshot.toUtf8())
                                                               .object()
                                                               .value("fileUrl")
                                                               .toString());
                        o.omitted.append(label.isEmpty() ? r.itemId : label);
                        if (archive && !r.source.isEmpty())
                            items.append(manifestItem(r, false));
                        continue;
                    }
                    const QString abs = root + QLatin1Char('/') + r.path;
                    const qint64 size = QFileInfo(abs).size();
                    total += size;
                    if (archive) {
                        items.append(manifestItem(r, true));
                        if (!seenHashes.contains(r.hash)) {
                            seenHashes.insert(r.hash);
                            picks.push_back({QStringLiteral("files/") + r.hash, abs, size});
                            files.append(QJsonObject{{"path", QStringLiteral("files/") + r.hash},
                                                     {"sha256", r.hash}});
                        }
                    } else {
                        QString base = upstreamName(QJsonDocument::fromJson(r.snapshot.toUtf8())
                                                        .object()
                                                        .value("fileUrl")
                                                        .toString());
                        if (base.isEmpty())
                            base = cleanLabel(r.itemId);
                        picks.push_back({uniqueName(used, base), abs, size});
                    }
                }
                o.included = int(picks.size());
                if (total > kMaxBytes) {
                    o.code = QStringLiteral("PAYLOAD_TOO_LARGE");
                    o.message = QStringLiteral("Ready originals exceed the limit of 2 GiB");
                    post([=] { finish(o); });
                    return;
                }
                QDir().mkpath(QFileInfo(destination).absolutePath());
                const QString part = destination + QStringLiteral(".part");
                ZipWriter zip;
                bool good = zip.open(part);
                qint64 written = 0;
                auto report = std::make_shared<QElapsedTimer>();
                report->start();
                for (const Pick &p : std::as_const(picks)) {
                    if (!good)
                        break;
                    const qint64 base = written;
                    good = zip.addFile(
                        p.name, p.path,
                        [&](qint64 n) {
                            if (report->elapsed() > 100) {
                                report->restart();
                                const qint64 at = base + n;
                                post([=] { progress(at, total); });
                            }
                        },
                        [&] { return !cancelled(); });
                    written += p.size;
                }
                if (good && archive) {
                    const QJsonObject manifest{{"format", "panbooru-archive-1"},
                                               {"items", items},
                                               {"files", files}};
                    good = zip.addBytes(QStringLiteral("manifest.json"),
                                        QJsonDocument(manifest).toJson(QJsonDocument::Compact));
                }
                good = good && zip.finish();
                if (good) {
                    QFile::remove(destination);
                    good = QFile::rename(part, destination);
                }
                if (!good) {
                    zip.abort();
                    QFile::remove(part);
                    const bool cancelled = zip.error() == QLatin1String("cancelled");
                    o.code = cancelled ? QStringLiteral("CANCELLED") : QStringLiteral("EXPORT_FAILED");
                    o.message = cancelled ? QStringLiteral("Export cancelled")
                                          : QStringLiteral("The download could not be prepared");
                } else {
                    o.ok = true;
                    o.path = destination;
                    o.bytes = QFileInfo(destination).size();
                }
                post([=] {
                    progress(total, total);
                    finish(o);
                });
            });
        });
}

void ExportService::exportItems(const QJsonObject &selection, Reply reply)
{
    if (refuseWrite(reply))
        return;
    const QString dir = defaultDirectory();
    QString dest = dir + QStringLiteral("/panbooru.zip");
    for (int i = 1; QFileInfo::exists(dest); ++i)
        dest = dir + QStringLiteral("/panbooru (%1).zip").arg(i);
    run(selection, dest, this, [](qint64, qint64) {}, [reply = std::move(reply)](const ExportOutcome &o) {
        if (!o.ok) {
            reply(Result::error(o.code, o.message));
            return;
        }
        reply(Result::success(QJsonObject{{"name", QFileInfo(o.path).fileName()},
                                          {"included", o.included},
                                          {"omitted", QJsonArray::fromStringList(o.omitted)},
                                          {"bytes", double(o.bytes)}}));
    });
}

} // namespace panbooru::backend
