#include "itemstore.h"
#include "core/postkey.h"
#include "core/savehash.h"

#include "query.h"
#include "removal.h"
#include "sqlutil.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <utility>

namespace panbooru::backend::library
{
namespace
{
QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString jsTrim(const QString &s)
{
    // Same set as `\s` for the characters that realistically occur around a URL.
    int start = 0;
    int end = int(s.size());
    const auto space = [](QChar c) {
        return c.isSpace() || c == QChar(0xfeff);
    };
    while (start < end && space(s.at(start)))
        ++start;
    while (end > start && space(s.at(end - 1)))
        --end;
    return s.mid(start, end - start);
}

bool pathEncode(uchar b)
{
    // WHATWG path percent-encode set: C0 controls, space, " # < > ? ^ ` { } and non-ASCII.
    return b <= 0x20 || b == 0x22 || b == 0x23 || b == 0x3c || b == 0x3e || b == 0x3f || b == 0x5e ||
           b == 0x60 || b == 0x7b || b == 0x7d || b >= 0x7f;
}

QString encodeSegment(const QString &segment)
{
    const QByteArray utf8 = segment.toUtf8();
    QString out;
    for (uchar b : utf8) {
        if (pathEncode(b))
            out += QStringLiteral("%%1").arg(b, 2, 16, QLatin1Char('0')).toUpper();
        else
            out += QLatin1Char(char(b));
    }
    return out;
}

bool dotSegment(const QString &s)
{
    const QString l = s.toLower();
    return l == QLatin1String(".") || l == QLatin1String("%2e");
}

bool doubleDotSegment(const QString &s)
{
    const QString l = s.toLower();
    return l == QLatin1String("..") || l == QLatin1String(".%2e") || l == QLatin1String("%2e.") ||
           l == QLatin1String("%2e%2e");
}

using Pairs = QList<std::pair<QString, QString>>; ///< key -> serialized JSON value

Pairs optionalPairs(const PostMetadata &m, const QString &canonicalUrl, bool withPreview)
{
    Pairs out;
    if (withPreview) {
        const QString preview = jsTrim(m.previewUrl);
        if (!preview.isEmpty()) {
            const QString canonical = canonicalFileUrl(preview);
            if (!canonical.isEmpty() && canonical != canonicalUrl)
                out.push_back({QStringLiteral("previewUrl"), jsQuote(canonical)});
        }
    }
    if (!m.rating.isEmpty())
        out.push_back({QStringLiteral("rating"), jsQuote(m.rating)});
    if (m.score && std::isfinite(*m.score))
        out.push_back({QStringLiteral("score"), jsNumber(*m.score)});
    if (m.fileSize && std::isfinite(*m.fileSize) && *m.fileSize >= 0)
        out.push_back({QStringLiteral("fileSize"), jsNumber(*m.fileSize)});
    if (m.postedAt && std::isfinite(*m.postedAt))
        out.push_back({QStringLiteral("postedAt"), jsNumber(*m.postedAt)});
    return out;
}

QString optionalFields(const PostMetadata &m, const QString &canonicalUrl)
{
    QString out;
    for (const auto &[key, value] : optionalPairs(m, canonicalUrl, true))
        out += QStringLiteral(",\"%1\":%2").arg(key, value);
    return out;
}

/// Appends fields a stored snapshot lacks (never overwrites). The text is extended in place so the
/// existing key order and number formatting stay exactly as written.
void enrichSnapshot(QSqlDatabase &db, const QString &itemId, const QString &snapshotId,
                    const PostMetadata &metadata)
{
    QSqlQuery q(db);
    if (!run(db, QStringLiteral("select snapshot from post_snapshots where id = ?"), {snapshotId}, &q) ||
        !q.next())
        return;
    const QString text = q.value(0).toString();
    q.finish();
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return;
    const QJsonObject current = doc.object();
    QString addition;
    for (const auto &[key, value] : optionalPairs(metadata, canonicalFileUrl(metadata.fileUrl), false))
        if (!current.contains(key))
            addition += QStringLiteral(",\"%1\":%2").arg(key, value);
    if (addition.isEmpty())
        return;
    QString updated = jsTrim(text);
    if (!updated.endsWith(u'}'))
        return;
    updated.chop(1);
    updated += (current.isEmpty() ? addition.mid(1) : addition) + u'}';
    run(db, QStringLiteral("update post_snapshots set snapshot = ? where id = ? and item_id = ?"),
        {updated, snapshotId, itemId});
}

} // namespace

bool addMissingPreviewUrl(QSqlDatabase &db, const QString &itemId, const QString &previewUrl)
{
    QSqlQuery q(db);
    if (!run(db,
             QStringLiteral("select post_snapshots.id, post_snapshots.snapshot from saved_items "
                            "join post_snapshots on post_snapshots.id = saved_items.snapshot_id "
                            "where saved_items.id = ?"),
             {itemId}, &q) ||
        !q.next())
        return false;
    const QString snapshotId = q.value(0).toString();
    const QString text = q.value(1).toString();
    q.finish();
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject() || doc.object().contains(QLatin1String("previewUrl")))
        return false;
    const QString canonical = canonicalFileUrl(jsTrim(previewUrl));
    if (canonical.isEmpty() ||
        canonical == canonicalFileUrl(doc.object().value(QLatin1String("fileUrl")).toString()))
        return false;
    QString updated = jsTrim(text);
    if (!updated.endsWith(u'}'))
        return false;
    updated.chop(1);
    updated += (doc.object().isEmpty() ? QString() : QStringLiteral(",")) +
               QStringLiteral("\"previewUrl\":") + jsQuote(canonical) + u'}';
    return run(db,
               QStringLiteral("update post_snapshots set snapshot = ? where id = ? and item_id = ?"),
               {updated, snapshotId, itemId});
}

namespace
{
struct ItemRef {
    QString id;
    QString snapshotId;
    QString mediaId;
};

/// The md5 to store for `m`: the booru's, else on Gelbooru the file name's (only Gelbooru names its
/// files by md5); "" when neither says.
QString itemMd5(const PostMetadata &m)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{32}$"));
    if (hex.match(m.md5).hasMatch())
        return m.md5.toLower();
    return m.source == core::kGelbooru ? store::md5FromFileUrl(m.fileUrl) : QString();
}

/// The upload date to store for `m`: its own, else for a Gelbooru post the library's estimate.
QVariant itemPostedAt(QSqlDatabase &db, const PostMetadata &m)
{
    if (m.postedAt && std::isfinite(*m.postedAt))
        return qint64(*m.postedAt);
    if (m.source == core::kGelbooru)
        if (const auto estimate = store::estimatedPostedAt(db, m.remoteId))
            return *estimate;
    return QVariant(QMetaType::fromType<qint64>());
}

QVariant nullable(const QString &text)
{
    return text.isEmpty() ? QVariant(QMetaType::fromType<QString>()) : QVariant(text);
}

/// How an item was found for a post (findItem).
struct ItemMatch {
    bool samePost = false; ///< The item is of this very post; else of another booru's post.
    bool sameFile = false; ///< Its file is known to be the post's.
};

/// The item `metadata` belongs to (see `existingItem`).
bool findItem(QSqlDatabase &db, const PostMetadata &m, ItemRef *out, ItemMatch *match)
{
    QSqlQuery q(db);
    const auto found = [&](const QString &where, const QVariantList &binds) {
        q.finish();
        if (!run(db, QStringLiteral("select id, snapshot_id, media_id, md5 from saved_items where ") + where,
                 binds, &q) ||
            !q.next())
            return false;
        out->id = q.value(0).toString();
        out->snapshotId = q.value(1).toString();
        out->mediaId = q.value(2).toString();
        return true;
    };
    *match = {true, true};
    if (found(QStringLiteral("metadata_hash = ?"), {metadataHash(m)}))
        return true;
    // The post itself, saved under other metadata (its tags changed since). With another md5 its
    // file was replaced: that is another item, so neither file is lost. A library may hold several
    // items of one post: the one known to have this file, else the oldest.
    const QString md5 = itemMd5(m);
    if (md5.isEmpty()
            ? found(QStringLiteral("source = ? and remote_id = ? order by saved_at, id limit 1"),
                    {m.source, m.remoteId})
            : found(QStringLiteral("source = ? and remote_id = ? and (md5 is null or md5 = ?) "
                                   "order by md5 is null, saved_at, id limit 1"),
                    {m.source, m.remoteId, md5})) {
        PostMetadata stored;
        match->sameFile = (!md5.isEmpty() && q.value(3).toString() == md5) ||
                          (metadataFromItem(db, out->id, &stored) &&
                           canonicalFileUrl(stored.fileUrl) == canonicalFileUrl(m.fileUrl));
        return true;
    }
    // The same file from another booru is the same item; another post of the same booru, or
    // another file of this post, is not.
    match->samePost = false;
    if (md5.isEmpty() ||
        exists(db, QStringLiteral("select 1 from saved_items where source = ? and remote_id = ?"),
               {m.source, m.remoteId}))
        return false;
    return found(QStringLiteral("md5 = ? and source <> ? order by saved_at, id limit 1"), {md5, m.source});
}

/// Existing item (enriched when it is this post) or a new one. An existing one keeps its metadata
/// hash and its tags, those it was saved with. Caller owns the transaction.
bool ensureItem(QSqlDatabase &db, const PostMetadata &m, qint64 now, ItemRef *out)
{
    ItemMatch match;
    if (findItem(db, m, out, &match)) {
        if (match.samePost) {
            // What only describes the file is not taken from what may be another one.
            PostMetadata facts = m;
            if (!match.sameFile)
                facts.fileSize.reset();
            enrichSnapshot(db, out->id, out->snapshotId, facts);
            // The stored date may be an estimate: the post's own replaces it.
            const bool ownDate = m.postedAt && std::isfinite(*m.postedAt);
            if (!run(db,
                     QStringLiteral("update saved_items set md5 = coalesce(md5, ?), posted_at = ") +
                         (ownDate ? QStringLiteral("coalesce(?, posted_at)")
                                  : QStringLiteral("coalesce(posted_at, ?)")) +
                         QStringLiteral(" where id = ?"),
                     {nullable(match.sameFile ? itemMd5(m) : QString()), itemPostedAt(db, m), out->id}))
                qWarning("saved item: storing its md5 and upload date failed");
        }
        return true;
    }
    const QString hash = metadataHash(m);
    out->id = newId();
    out->snapshotId = newId();
    out->mediaId.clear();
    if (!run(db,
             QStringLiteral("insert into saved_items (id, metadata_hash, hash_version, saved_at, "
                            "snapshot_id, source, remote_id, media_id, retention_state, md5, "
                            "posted_at) values (?, ?, ?, ?, ?, ?, ?, null, 'retained', ?, ?)"),
             {out->id, hash, kHashVersion, now, out->snapshotId, m.source, m.remoteId,
              nullable(itemMd5(m)), itemPostedAt(db, m)}))
        return false;
    return run(db,
               QStringLiteral("insert into post_snapshots (id, item_id, snapshot, source, remote_id, "
                              "fetched_at) values (?, ?, ?, ?, ?, ?)"),
               {out->snapshotId, out->id, snapshotJson(m), m.source, m.remoteId, now});
}

void ensureOriginalJob(QSqlDatabase &db, const QString &itemId, const QString &fileUrl)
{
    const QString dedup = QStringLiteral("original:") + itemId;
    if (exists(db, QStringLiteral("select 1 from jobs where dedup_key = ?"), {dedup}))
        return;
    run(db,
        QStringLiteral("insert into jobs (id, kind, item_id, dedup_key, state, attempts, next_attempt_at, "
                       "lease_until, progress, error, file_url, expected_hash) "
                       "values (?, 'original', ?, ?, 'queued', 0, null, null, 0, null, ?, null)"),
        {newId(), itemId, dedup, canonicalFileUrl(fileUrl)});
}

/// Whether the item's original is stored.
bool originalReady(QSqlDatabase &db, const QString &itemId)
{
    return exists(db,
                  QStringLiteral("select 1 from saved_items join media_objects on media_objects.id = "
                                 "saved_items.media_id where saved_items.id = ? and "
                                 "media_objects.state = 'ready'"),
                  {itemId});
}

QString originalState(QSqlDatabase &db, const QString &mediaId)
{
    if (mediaId.isEmpty())
        return QStringLiteral("queued");
    return scalar(db, QStringLiteral("select state from media_objects where id = ?"), {mediaId})
                       .toString() == QLatin1String("ready")
               ? QStringLiteral("ready")
               : QStringLiteral("queued");
}

SaveResult failure(const QString &message)
{
    SaveResult r;
    r.ok = false;
    r.error = message;
    return r;
}
} // namespace

QHash<QString, QString> itemsForPosts(QSqlDatabase &db, const QList<PostRef> &posts)
{
    return itemsForPosts(db, posts, QString());
}

QHash<QString, QString> itemsForPosts(QSqlDatabase &db, const QList<PostRef> &posts,
                                      const QString &within, const QVariantList &withinBinds)
{
    const QString condition =
        within.isEmpty() ? QString() : QStringLiteral(" and (%1)").arg(within);
    QSqlQuery exact(db);
    exact.prepare(QStringLiteral("select id from saved_items where source = ? and remote_id = ?%1 "
                                 "order by saved_at, id limit 1")
                      .arg(condition));
    // An md5 match counts only between different boorus: two posts with one file on the same
    // booru stay two posts (as findItem does for saves).
    QSqlQuery sameFile(db);
    sameFile.prepare(QStringLiteral("select id from saved_items where md5 = ? and source <> ?%1 "
                                    "order by saved_at, id limit 1")
                         .arg(condition));
    const auto first = [&](QSqlQuery &q, const QVariantList &binds) {
        for (const QVariant &b : binds + withinBinds)
            q.addBindValue(b);
        QString id;
        if (q.exec() && q.next())
            id = q.value(0).toString();
        q.finish();
        return id;
    };
    QHash<QString, QString> out;
    for (const PostRef &post : posts) {
        const core::PostKey key = core::PostKey::parse(post.key);
        if (key.id.isEmpty() || out.contains(post.key))
            continue;
        QString id = first(exact, {key.booru, key.id});
        if (id.isEmpty() && !post.md5.isEmpty())
            id = first(sameFile, {post.md5.toLower(), key.booru});
        if (!id.isEmpty())
            out.insert(post.key, id);
    }
    return out;
}

QString existingItem(QSqlDatabase &db, const PostMetadata &metadata)
{
    ItemRef item;
    ItemMatch match;
    return findItem(db, metadata, &item, &match) ? item.id : QString();
}

QString canonicalFileUrl(const QString &input)
{
    // Leading/trailing C0 controls and spaces go; tabs and newlines inside are dropped.
    QString url = input;
    int start = 0;
    int end = int(url.size());
    while (start < end && url.at(start).unicode() <= 0x20)
        ++start;
    while (end > start && url.at(end - 1).unicode() <= 0x20)
        --end;
    url = url.mid(start, end - start);
    url.remove(u'\t');
    url.remove(u'\n');
    url.remove(u'\r');

    static const QRegularExpression schemeRe(QStringLiteral("^([A-Za-z][A-Za-z0-9+.-]*):"));
    const QRegularExpressionMatch sm = schemeRe.match(url);
    if (!sm.hasMatch())
        return {};
    const QString scheme = sm.captured(1).toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return {};
    QString rest = url.mid(sm.capturedLength());
    int skip = 0;
    while (skip < rest.size() && (rest.at(skip) == u'/' || rest.at(skip) == u'\\'))
        ++skip;
    rest = rest.mid(skip);

    int cut = int(rest.size());
    for (int i = 0; i < rest.size(); ++i) {
        const QChar c = rest.at(i);
        if (c == u'/' || c == u'\\' || c == u'?' || c == u'#') {
            cut = i;
            break;
        }
    }
    QString authority = rest.left(cut);
    QString remainder = rest.mid(cut);
    const int at = int(authority.lastIndexOf(u'@'));
    if (at >= 0)
        authority = authority.mid(at + 1);

    QString host = authority;
    QString portText;
    const int colon = int(authority.lastIndexOf(u':'));
    if (colon >= 0 && !authority.mid(colon).contains(u']')) {
        host = authority.left(colon);
        portText = authority.mid(colon + 1);
    }
    host = QUrl::fromPercentEncoding(host.toUtf8());
    if (host.isEmpty())
        return {};
    bool ascii = true;
    for (QChar c : host)
        if (c.unicode() >= 0x80)
            ascii = false;
    host = ascii ? host.toLower() : QString::fromLatin1(QUrl::toAce(host));
    if (host.isEmpty())
        return {};
    QString port;
    if (!portText.isEmpty()) {
        bool ok = false;
        const int value = portText.toInt(&ok);
        if (!ok || value < 0 || value > 65535)
            return {};
        const int def = scheme == QLatin1String("https") ? 443 : 80;
        if (value != def)
            port = QStringLiteral(":") + QString::number(value);
    }

    int pathEnd = int(remainder.size());
    for (int i = 0; i < remainder.size(); ++i)
        if (remainder.at(i) == u'?' || remainder.at(i) == u'#') {
            pathEnd = i;
            break;
        }
    QString path = remainder.left(pathEnd);
    path.replace(u'\\', u'/');
    QStringList out;
    if (!path.isEmpty()) {
        const QStringList segments = path.mid(1).split(u'/'); // keeps empty segments
        for (int i = 0; i < segments.size(); ++i) {
            const QString &seg = segments.at(i);
            const bool last = i == segments.size() - 1;
            if (doubleDotSegment(seg)) {
                if (!out.isEmpty())
                    out.removeLast();
                if (last)
                    out.append(QString());
            } else if (dotSegment(seg)) {
                if (last)
                    out.append(QString());
            } else {
                out.append(encodeSegment(seg));
            }
        }
    }
    return scheme + QStringLiteral("://") + host + port + QLatin1Char('/') + out.join(QLatin1Char('/'));
}

QString metadataHash(const PostMetadata &m)
{
    return core::metadataHash(m.source, m.remoteId, m.tags, m.width, m.height,
                              canonicalFileUrl(m.fileUrl));
}

QString snapshotJson(const PostMetadata &m)
{
    const QString canonical = canonicalFileUrl(m.fileUrl);
    return QStringLiteral("{\"source\":") + jsQuote(m.source) + QStringLiteral(",\"remoteId\":") +
           jsQuote(m.remoteId) + QStringLiteral(",\"tags\":") +
           core::jsonStringArray(core::sortedTags(m.tags)) +
           QStringLiteral(",\"width\":") + jsNumber(m.width) + QStringLiteral(",\"height\":") +
           jsNumber(m.height) + QStringLiteral(",\"fileUrl\":") + jsQuote(canonical) +
           optionalFields(m, canonical) + u'}';
}

bool validMetadata(const PostMetadata &m)
{
    return !m.remoteId.isEmpty() && !m.source.isEmpty() && std::isfinite(m.width) &&
           std::isfinite(m.height) && !canonicalFileUrl(m.fileUrl).isEmpty();
}

bool metadataFromItem(QSqlDatabase &db, const QString &itemId, PostMetadata *out)
{
    QSqlQuery q(db);
    if (!run(db,
             QStringLiteral("select post_snapshots.snapshot from saved_items join post_snapshots on "
                            "post_snapshots.id = saved_items.snapshot_id where saved_items.id = ?"),
             {itemId}, &q) ||
        !q.next())
        return false;
    const QJsonObject s = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
    if (!s.value(QLatin1String("remoteId")).isString() || !s.value(QLatin1String("fileUrl")).isString())
        return false;
    PostMetadata m;
    m.source = s.value(QLatin1String("source")).isString() ? s.value(QLatin1String("source")).toString()
                                                            : QStringLiteral("gelbooru");
    m.remoteId = s.value(QLatin1String("remoteId")).toString();
    for (const QJsonValue &t : s.value(QLatin1String("tags")).toArray())
        if (t.isString())
            m.tags.append(t.toString());
    m.width = s.value(QLatin1String("width")).toDouble(std::nan(""));
    m.height = s.value(QLatin1String("height")).toDouble(std::nan(""));
    m.fileUrl = s.value(QLatin1String("fileUrl")).toString();
    m.previewUrl = s.value(QLatin1String("previewUrl")).toString();
    m.rating = s.value(QLatin1String("rating")).toString();
    const auto number = [&](const char *key) -> std::optional<double> {
        const QJsonValue v = s.value(QLatin1String(key));
        if (v.isDouble() && std::isfinite(v.toDouble()))
            return v.toDouble();
        return std::nullopt;
    };
    m.score = number("score");
    m.fileSize = number("fileSize");
    m.postedAt = number("postedAt");
    if (!std::isfinite(m.width) || !std::isfinite(m.height))
        return false;
    *out = m;
    return true;
}

SaveResult ensureSavedItem(QSqlDatabase &db, const PostMetadata &metadata, qint64 now)
{
    if (!validMetadata(metadata))
        return failure(QStringLiteral("Post metadata is invalid"));
    Transaction tx(db);
    ItemRef item;
    if (!ensureItem(db, metadata, now, &item))
        return failure(QStringLiteral("saved item was not stored"));
    ensureOriginalJob(db, item.id, metadata.fileUrl);
    SaveResult r;
    r.itemId = item.id;
    r.original = originalState(db, item.mediaId);
    if (!tx.commit())
        return failure(QStringLiteral("could not commit"));
    return r;
}

SaveResult saveFavorite(QSqlDatabase &db, const PostMetadata &metadata, qint64 now,
                        std::optional<qint64> favoritedAt, bool imported)
{
    if (!validMetadata(metadata))
        return failure(QStringLiteral("Post metadata is invalid"));
    Transaction tx(db);
    ItemRef item;
    if (!ensureItem(db, metadata, now, &item))
        return failure(QStringLiteral("saved item was not stored"));
    if (!run(db,
             QStringLiteral("insert into favorites (item_id, favorited_at, imported) values (?, ?, ?) "
                            "on conflict do nothing"),
             {item.id, favoritedAt.value_or(now), imported ? 1 : 0}))
        return failure(QStringLiteral("favorite was not stored"));
    ensureOriginalJob(db, item.id, metadata.fileUrl);
    SaveResult r;
    r.itemId = item.id;
    r.membership = QStringLiteral("favorite");
    r.original = originalState(db, item.mediaId);
    if (!tx.commit())
        return failure(QStringLiteral("could not commit"));
    return r;
}

SaveResult saveAlbumMembership(QSqlDatabase &db, const PostMetadata &metadata, const QString &albumId,
                               qint64 now)
{
    if (!validMetadata(metadata))
        return failure(QStringLiteral("Post metadata is invalid"));
    if (!exists(db, QStringLiteral("select 1 from albums where id = ?"), {albumId}))
        return failure(QStringLiteral("Album was not found"));
    Transaction tx(db);
    ItemRef item;
    if (!ensureItem(db, metadata, now, &item))
        return failure(QStringLiteral("saved item was not stored"));
    QSqlQuery q(db);
    if (!run(db,
             QStringLiteral("insert into album_items (album_id, item_id, added_at) values (?, ?, ?) "
                            "on conflict do nothing"),
             {albumId, item.id, now}, &q))
        return failure(QStringLiteral("album post was not stored"));
    const bool added = q.numRowsAffected() > 0;
    q.finish();
    if (added)
        run(db, QStringLiteral("update albums set updated_at = ? where id = ?"), {now, albumId});
    ensureOriginalJob(db, item.id, metadata.fileUrl);
    SaveResult r;
    r.itemId = item.id;
    r.membership = QStringLiteral("album");
    r.original = originalState(db, item.mediaId);
    r.added = added;
    if (!tx.commit())
        return failure(QStringLiteral("could not commit"));
    return r;
}

void restartOriginal(QSqlDatabase &db, const QString &itemId, const QString &fileUrl)
{
    if (originalReady(db, itemId))
        return;
    const QVariant url = nullable(canonicalFileUrl(fileUrl));
    const QString dedup = QStringLiteral("original:") + itemId;
    // A queued one may be waiting for a host that is down (and not even have been tried yet).
    run(db,
        QStringLiteral("update jobs set state = 'queued', attempts = 0, next_attempt_at = null, "
                       "lease_until = null, progress = 0, error = null, file_url = coalesce(?, "
                       "file_url) where dedup_key = ? and (state in ('failed', 'dismissed') or "
                       "(state = 'queued' and file_url <> ?))"),
        {url, dedup, url});
    // The running transfer goes on; if it fails, JobService asks for this copy next.
    run(db,
        QStringLiteral("update jobs set file_url = ? where dedup_key = ? and state = 'leased' and "
                       "file_url <> ?"),
        {url, dedup, url});
}

bool removeMemberships(QSqlDatabase &db, const QList<MembershipRemoval> &removals, qint64 now,
                       QStringList *releasedPaths, QStringList *removedItems,
                       const QString &actionId)
{
    const QStringList released = expireRemovals(db, now); // purged, whatever happens below
    if (releasedPaths)
        *releasedPaths = released;
    QList<HeldMembership> entries;
    QStringList more;
    {
        Transaction tx(db);
        for (const MembershipRemoval &removal : removals) {
            if (removal.kind == QLatin1String("favorite")) {
                QSqlQuery q(db);
                if (!run(db, QStringLiteral("select favorited_at, imported from favorites where item_id = ?"),
                         {removal.itemId}, &q) ||
                    !q.next())
                    continue;
                HeldMembership held;
                held.itemId = removal.itemId;
                held.kind = removal.kind;
                held.addedAt = q.value(0).toLongLong();
                held.imported = q.value(1).toInt();
                q.finish();
                if (!run(db, QStringLiteral("delete from favorites where item_id = ?"), {removal.itemId}))
                    return false;
                entries.append(held);
            } else if (!removal.albumId.isEmpty()) {
                QSqlQuery q(db);
                if (!run(db,
                         QStringLiteral("select added_at from album_items where album_id = ? and item_id = ?"),
                         {removal.albumId, removal.itemId}, &q) ||
                    !q.next())
                    continue;
                HeldMembership held;
                held.itemId = removal.itemId;
                held.kind = removal.kind;
                held.albumId = removal.albumId;
                held.addedAt = q.value(0).toLongLong();
                q.finish();
                if (!run(db, QStringLiteral("delete from album_items where album_id = ? and item_id = ?"),
                         {removal.albumId, removal.itemId}))
                    return false;
                run(db, QStringLiteral("update albums set updated_at = ? where id = ?"),
                    {now, removal.albumId});
                entries.append(held);
            }
        }
        if (entries.isEmpty())
            return false;
        more = recordHold(db, entries, now, {}, actionId);
        if (!tx.commit())
            return false;
    }
    if (removedItems)
        for (const HeldMembership &held : std::as_const(entries))
            removedItems->append(held.itemId);
    if (releasedPaths)
        *releasedPaths += more;
    return true;
}

} // namespace panbooru::backend::library
