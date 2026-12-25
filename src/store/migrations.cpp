#include "migrations.h"

#include "itemcolumns.h"
#include "tagdecode.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>

namespace panbooru::store
{
namespace
{
// Version 1: the legacy schema at its final shape, minus auth tables (owner, sessions,
// source_credentials, workspace_leases). Migrations are append-only: never edit an entry.
const char *const kV1 = R"SQL(
CREATE TABLE media_objects (
	id text primary key,
	content_hash text unique,
	relative_path text,
	mime text,
	byte_size integer,
	verified_at integer,
	state text not null
);
CREATE TABLE saved_items (
	id text primary key,
	metadata_hash text not null unique,
	hash_version integer not null,
	saved_at integer not null,
	snapshot_id text not null,
	source text not null,
	remote_id text not null,
	media_id text references media_objects(id),
	retention_state text not null
);
CREATE TABLE post_snapshots (
	id text primary key,
	item_id text not null references saved_items(id),
	snapshot text not null,
	source text not null,
	remote_id text not null,
	fetched_at integer not null
);
CREATE TABLE favorites (
	item_id text primary key references saved_items(id),
	favorited_at integer not null
, imported integer not null default 0);
CREATE TABLE albums (
	id text primary key,
	name text not null,
	created_at integer not null
, updated_at integer not null default 0, pinned integer not null default 0, pin_order integer, temporary_open integer not null default 0, temporary_opened_at integer, cover_saved integer not null default 0, cover_primary text, cover_support_1 text, cover_support_2 text, cover_support_3 text, cover_auto_stopped integer not null default 0);
CREATE TABLE album_items (
	album_id text not null references albums(id),
	item_id text not null references saved_items(id),
	added_at integer not null,
	primary key (album_id, item_id)
);
CREATE TABLE jobs (
	id text primary key,
	kind text not null,
	item_id text not null references saved_items(id),
	dedup_key text not null unique,
	state text not null,
	attempts integer not null,
	next_attempt_at integer,
	lease_until integer,
	progress integer not null,
	error text,
	file_url text not null,
	expected_hash text
);
CREATE TABLE removal_actions (
	id text primary key,
	removed_at integer not null,
	expires_at integer not null
);
CREATE TABLE removal_memberships (
	action_id text not null references removal_actions(id) on delete cascade,
	item_id text not null,
	kind text not null,
	album_id text,
	added_at integer not null
, imported integer not null default 0);
CREATE UNIQUE INDEX removal_memberships_identity
	on removal_memberships (action_id, item_id, kind, ifnull(album_id, ''));
CREATE TABLE source_tags (
	source text not null,
	name text not null,
	category text not null,
	fetched_at integer not null, count integer not null default 0,
	primary key (source, name)
);
CREATE TABLE derivatives (
	id text primary key,
	source_identity text not null,
	recipe text not null,
	width integer not null,
	height integer not null,
	format text not null,
	relative_path text not null,
	byte_size integer not null,
	label text,
	unique (source_identity, recipe)
);
CREATE TABLE saved_searches (
	id text primary key,
	name text not null,
	type text not null check (type in ('search', 'artist', 'character')),
	query text not null,
	rating text not null,
	media text not null,
	sort text not null check (sort in ('Newest', 'Oldest', 'Highest score', 'Random')),
	cover_saved integer not null default 0,
	cover_primary text,
	cover_support_1 text,
	cover_support_2 text,
	cover_support_3 text,
	created_at integer not null,
	updated_at integer not null
, cover_auto_stopped integer not null default 0, posted_from text not null default '', posted_to text not null default '');
CREATE TABLE workspaces (
	id text primary key,
	name text not null,
	checkpoint text not null,
	updated_at integer not null,
	last_accessed_at integer not null,
	created_at integer not null
);
CREATE TABLE posted_id_samples (
	source text not null,
	id integer not null,
	posted_at integer not null,
	primary key (source, id)
);
CREATE INDEX posted_id_samples_posted_at on posted_id_samples (source, posted_at);
CREATE UNIQUE INDEX saved_searches_applied
	on saved_searches (query, rating, media, sort, posted_from, posted_to);
CREATE TABLE "collection_imports" (
	id text primary key,
	operation text not null check (operation in ('add', 'remove')),
	destination_kind text not null check (destination_kind in ('favorite', 'album')),
	destination_album_id text,
	source_kind text not null check (source_kind in ('gelbooru', 'favorites', 'album', 'saved-search', 'gelbooru-favorites')),
	source_album_id text,
	query text not null,
	rating text not null,
	media text not null,
	sort text not null,
	posted_from text not null default '',
	posted_to text not null default '',
	from_id integer,
	to_id integer,
	random_seed integer not null,
	excluded_ids text not null,
	page_cursor integer not null,
	added_count integer not null,
	examined_count integer not null default 0,
	total integer,
	state text not null check (state in ('queued', 'leased', 'paused', 'cancelled', 'succeeded', 'failed')),
	error text,
	lease_until integer,
	created_at integer not null,
	updated_at integer not null, phase text not null default 'list',
	check (
		(destination_kind = 'favorite' and destination_album_id is null)
		or (destination_kind = 'album' and destination_album_id is not null)
	),
	check (
		(source_kind = 'album' and source_album_id is not null)
		or (source_kind != 'album' and source_album_id is null)
	)
);
CREATE INDEX collection_imports_state on collection_imports (state, created_at, id);
CREATE TABLE favorite_import_entries (
					import_id text not null,
					position integer not null,
					post_id text not null,
					added_at integer,
					metadata text,
					saved integer not null default 0,
					primary key (import_id, position)
				);
)SQL";

// Version 2: safe mode (docs/SAFE-MODE-PLAN.md). A workspace's mode is fixed at creation; albums
// show in safe workspaces only when marked; saved-search covers record whether every slot was safe.
const char *const kV2 = R"SQL(
ALTER TABLE workspaces ADD COLUMN safe_mode integer not null default 0;
ALTER TABLE albums ADD COLUMN show_in_safe_mode integer not null default 0;
ALTER TABLE saved_searches ADD COLUMN cover_unsafe integer not null default 0;
)SQL";

// Version 3: remote media refs. QML holds opaque "r:<hash>" refs for unsaved posts; the backend
// keeps the upstream URL behind each one here so refs in stored checkpoints resolve after a
// restart. Rows not seen for 90 days are pruned at startup, except those a stored checkpoint uses.
const char *const kV3 = R"SQL(
CREATE TABLE remote_media (
	ref text primary key,
	url text not null,
	seen_at integer not null
);
CREATE INDEX remote_media_seen_at ON remote_media (seen_at);
)SQL";

// Version 4: deleting an album is undoable. The removal keeps the album row as JSON; its
// memberships are held in removal_memberships like any other removal.
const char *const kV4 = R"SQL(
ALTER TABLE removal_actions ADD COLUMN album text;
)SQL";

// Version 5: indexes for lookups that scanned whole tables (EXPLAIN QUERY PLAN): album
// membership by item, saved items by upstream id (every search page), snapshots and jobs by item,
// and the download queue's claim.
const char *const kV5 = R"SQL(
CREATE INDEX album_items_item ON album_items (item_id);
CREATE INDEX saved_items_remote ON saved_items (source, remote_id);
CREATE INDEX post_snapshots_item ON post_snapshots (item_id);
CREATE INDEX jobs_item ON jobs (item_id);
CREATE INDEX jobs_queue ON jobs (kind, state);
)SQL";

// Version 6: tag blacklist (docs/features/tag-blacklist.md). One list per scope, as typed in the
// editor: scope is 'global' or a workspace id. Each workspace has a switch for the global list.
// Deleting a workspace deletes its list (the trigger body stays on one line: statements are
// split on ";\n").
const char *const kV6 = R"SQL(
CREATE TABLE blacklist_lists (
	scope text primary key,
	text text not null
);
ALTER TABLE workspaces ADD COLUMN blacklist_global integer not null default 1;
CREATE TRIGGER workspaces_delete_blacklist AFTER DELETE ON workspaces BEGIN DELETE FROM blacklist_lists WHERE scope = old.id; END;
)SQL";

// Version 7: tag blacklist for collection imports. The list (JSON `{tags, ratings}`) a Gelbooru
// import was queued with, so a resumed import sends the same terms. Null for imports queued
// before (and for imports that send none).
const char *const kV7 = R"SQL(
ALTER TABLE collection_imports ADD COLUMN blacklist text;
)SQL";

// v8: Gelbooru notes of saved posts (docs/superpowers/specs/2026-12-13-post-notes-design.md).
// `notes` is a JSON array of {id, x, y, width, height, body}; written once, never refreshed. An
// empty array means the source was asked and had none.
const char *const kV8 = R"SQL(
CREATE TABLE post_notes (
	item_id text primary key references saved_items(id),
	notes text not null,
	fetched_at integer not null
);
)SQL";

// v9: search downloads (docs/features/search-downloads.md). A download walks a frozen Gelbooru
// query by id into a folder outside the library; one row per written or skipped post. `search` is
// the descriptor JSON, `options` {template, sidecars, limit, videos}, `post` the post's manifest
// fields.
const char *const kV9 = R"SQL(
CREATE TABLE search_downloads (
	id text primary key,
	name text not null,
	folder text not null,
	search text not null,
	tags text not null,
	from_id integer,
	to_id integer,
	excluded_ids text not null default '[]',
	options text not null,
	safe integer not null default 0,
	state text not null check (state in ('queued', 'running', 'paused', 'failed', 'done')),
	phase text not null default 'walk' check (phase in ('walk', 'skipped')),
	cursor integer,
	total integer,
	error text,
	created_at integer not null,
	updated_at integer not null
);
CREATE TABLE search_download_files (
	download_id text not null,
	post_id integer not null,
	state text not null check (state in ('written', 'skipped', 'retry')),
	file text,
	sidecars text not null default '[]',
	size integer not null default 0,
	md5 text,
	sha256 text,
	mime text,
	post text not null,
	error text,
	primary key (download_id, post_id)
);
CREATE INDEX search_download_files_name ON search_download_files (download_id, file);
)SQL";

// v10: safe-mode tag checks (docs/superpowers/specs/2026-12-13-safe-mode-tag-suggestions-design.md).
// `tag_safety`: a tag's General post count, its total when checked, and when. `tag_safety_warmup`:
// how far the background walk over the most-used tags got (`next_page`), and whether it finished.
const char *const kV10 = R"SQL(
CREATE TABLE tag_safety (
	source text not null,
	name text not null,
	general_count integer not null,
	total integer not null,
	checked_at integer not null,
	primary key (source, name)
);
CREATE TABLE tag_safety_warmup (
	source text primary key,
	next_page integer not null,
	done integer not null default 0
);
)SQL";

// v11: tags decoded. Gelbooru HTML-escapes tag names in a post's `tags` field and the legacy
// server stored them that way; saves decode them since 22a26db. No schema change: the data step
// (decodeStoredTags, tagdecode.h) decodes every stored tag, recomputes the item hashes and merges
// the duplicates saving an escaped post again created.
bool decodeTagsStep(QSqlDatabase &db, QString *error)
{
    return decodeStoredTags(db, error);
}

// v12: several boorus (docs/superpowers/specs/2026-12-17-multi-booru-design.md). A saved item
// keeps its file's md5 (one file saved from two boorus is one item) and its upload date (Newest
// and Oldest: ids are not comparable between boorus). `boorus` holds one profile per booru,
// Gelbooru first. A saved search and a collection import name their booru. The data step
// (fillItemColumns, itemcolumns.h) fills md5 and posted_at from what the library knows.
const char *const kV12 = R"SQL(
ALTER TABLE saved_items ADD COLUMN md5 text;
ALTER TABLE saved_items ADD COLUMN posted_at integer;
CREATE INDEX saved_items_md5 ON saved_items (md5);
CREATE TABLE boorus (
	id text primary key,
	profile text not null,
	enabled integer not null default 1,
	is_default integer not null default 0,
	position integer not null,
	icon blob
);
INSERT INTO boorus (id, profile, enabled, is_default, position) VALUES ('gelbooru', '{}', 1, 1, 0);
ALTER TABLE saved_searches ADD COLUMN booru text not null default 'gelbooru';
DROP INDEX saved_searches_applied;
CREATE UNIQUE INDEX saved_searches_applied
	ON saved_searches (query, rating, media, sort, posted_from, posted_to, booru);
ALTER TABLE collection_imports ADD COLUMN booru text not null default 'gelbooru';
)SQL";

// v13: safe-mode tag checks forgotten. Checks before this version counted an aliased tag's
// target (on Gelbooru `yuri_sex` searches as `yuri`), so a mostly explicit alias could pass. The
// checks now hide such a tag; every tag is checked again and the warm-up starts over.
const char *const kV13 = R"SQL(
DELETE FROM tag_safety;
DELETE FROM tag_safety_warmup;
)SQL";

// v14: Multi-Booru. A saved search remembers whether it asks every usable booru (`multi`) and the
// boorus left out (`left_out`: booru ids, sorted, comma-separated; empty when none or when multi is
// 0). Both are part of the search's identity, so the unique index gains them; existing rows keep
// 0 and '' and stay unique. `tag_matches` holds which tag of a booru stands for a typed one; the
// evidence tables are for matches learned from posts that two boorus share.
const char *const kV14 = R"SQL(
ALTER TABLE saved_searches ADD COLUMN multi integer not null default 0;
ALTER TABLE saved_searches ADD COLUMN left_out text not null default '';
DROP INDEX saved_searches_applied;
CREATE UNIQUE INDEX saved_searches_applied
	ON saved_searches (query, rating, media, sort, posted_from, posted_to, booru, multi, left_out);
CREATE TABLE tag_matches (
	source text not null,          -- booru id
	name text not null,            -- the typed tag
	match text,                    -- the booru's tag; NULL: missing
	how text not null,             -- 'user' | 'same' | 'folded' | 'qualifier' | 'learned' | 'missing'
	checked_at integer not null,
	primary key (source, name)
);
-- The rows of the name '' are no typed tag's: `posts` counts the files that have `candidate`
-- there. A candidate's first row for a name takes its `against` from them (TagMatcher).
CREATE TABLE tag_evidence (
	source text not null, name text not null,
	candidate text not null,       -- a tag of the booru; '' counts the shared files themselves
	posts integer not null,        -- shared files with `name` (and `candidate` there)
	against integer not null default 0, -- those without `name` (and `candidate` there) since
	primary key (source, name, candidate)
);
CREATE TABLE tag_evidence_posts (source text not null, md5 text not null, primary key (source, md5));
)SQL";

// v15: an index for finding the items that use an original (each purged item asks), and the safe
// mode of the workspace a collection import was queued in, so that a resumed import still knows
// it. Imports queued before have 0.
const char *const kV15 = R"SQL(
CREATE INDEX saved_items_media ON saved_items (media_id);
ALTER TABLE collection_imports ADD COLUMN safe integer not null default 0;
)SQL";

// v16: imports of a search for Animated images and Videos start over: they read pages of all kinds before,
// and the search now asks for these two only, whose pages are others. What they added stays and is
// not added or counted again. A failed one can be retried, so it starts over too.
const char *const kV16 = R"SQL(
UPDATE collection_imports SET page_cursor = 0, total = null
WHERE source_kind IN ('gelbooru', 'saved-search')
	AND state IN ('queued', 'leased', 'paused', 'failed')
	AND media LIKE '%"Animated images"%' AND media LIKE '%"Videos"%' AND media NOT LIKE '%"Images"%';
)SQL";

// v17: a remove import whose undo a newer removal replaced keeps none: what it still removes can't
// be undone, also once the newer removal is over.
const char *const kV17 = R"SQL(
ALTER TABLE collection_imports ADD COLUMN undo_lost integer not null default 0;
)SQL";

// v18: what the posts on a saved search's cover are tagged with, so that their stored previews can be
// checked against the blacklist: {"<post key>": {"tags": [...], "rating": "..."}}. Imports that add
// posts keep adding everything, as when they were queued: one queued in a safe workspace now only
// adds General posts, whose pages are others. The ended ones too: they tell which failures a newer
// import replaced.
const char *const kV18 = R"SQL(
ALTER TABLE saved_searches ADD COLUMN cover_tags text;
UPDATE collection_imports SET safe = 0 WHERE operation = 'add';
)SQL";

const QList<Migration> &all()
{
    static const QList<Migration> list = {
        {1, QString::fromUtf8(kV1)},
        {2, QString::fromUtf8(kV2)},
        {3, QString::fromUtf8(kV3)},
        {4, QString::fromUtf8(kV4)},
        {5, QString::fromUtf8(kV5)},
        {6, QString::fromUtf8(kV6)},
        {7, QString::fromUtf8(kV7)},
        {8, QString::fromUtf8(kV8)},
        {9, QString::fromUtf8(kV9)},
        {10, QString::fromUtf8(kV10)},
        {11, QString(), &decodeTagsStep},
        {12, QString::fromUtf8(kV12), &fillItemColumns},
        {13, QString::fromUtf8(kV13)},
        {14, QString::fromUtf8(kV14)},
        {15, QString::fromUtf8(kV15)},
        {16, QString::fromUtf8(kV16)},
        {17, QString::fromUtf8(kV17)},
        {18, QString::fromUtf8(kV18)},
    };
    return list;
}
} // namespace

const QList<Migration> &migrations()
{
    return all();
}

int latestVersion()
{
    return all().last().version;
}

static bool exec(QSqlDatabase &db, const QString &sql, QString *error)
{
    QSqlQuery q(db);
    if (!q.exec(sql)) {
        *error = q.lastError().text();
        return false;
    }
    return true;
}

QString backupFileName(int version)
{
    return QStringLiteral("library.v%1-backup.sqlite").arg(version);
}

/// Copies the library to `dir` (see `migrate`). Written under a temporary name and renamed, so an
/// interrupted copy never looks like a finished one.
static bool backUp(QSqlDatabase &db, const QString &dir, int version, QString *error)
{
    const QString target = QDir(dir).filePath(backupFileName(version));
    if (QFileInfo::exists(target))
        return true;
    const QString part = target + QStringLiteral(".part");
    QFile::remove(part);
    QString quoted = part;
    quoted.replace(QLatin1Char('\''), QStringLiteral("''"));
    if (!exec(db, QStringLiteral("vacuum into '%1'").arg(quoted), error)) {
        QFile::remove(part);
        *error = QStringLiteral("Could not back the library up before upgrading it: %1").arg(*error);
        return false;
    }
    if (!QFile::rename(part, target)) {
        QFile::remove(part);
        *error = QStringLiteral("Could not store the library backup %1").arg(target);
        return false;
    }
    return true;
}

bool migrate(QSqlDatabase &db, QString *error, const QString &backupDir)
{
    QString err;
    if (!exec(db, QStringLiteral("create table if not exists schema_migrations (version integer "
                                 "primary key, applied_at integer not null, checksum text not null)"),
              &err)) {
        if (error)
            *error = err;
        return false;
    }
    int current = 0;
    {
        QSqlQuery q(db);
        q.exec(QStringLiteral("select coalesce(max(version), 0) from schema_migrations"));
        if (q.next())
            current = q.value(0).toInt();
    }
    if (current > latestVersion()) {
        if (error)
            *error = QStringLiteral("Library was written by a newer Panbooru (schema %1, this build "
                                    "knows %2).")
                         .arg(current)
                         .arg(latestVersion());
        return false;
    }
    if (current > 0 && current < latestVersion() && !backupDir.isEmpty() &&
        !backUp(db, backupDir, current, &err)) {
        if (error)
            *error = err;
        return false;
    }
    for (const Migration &m : all()) {
        if (m.version <= current)
            continue;
        if (!db.transaction()) {
            if (error)
                *error = db.lastError().text();
            return false;
        }
        bool ok = true;
        // QSqlQuery runs one statement at a time; migrations are split on ";\n".
        for (const QString &stmt : m.sql.split(QStringLiteral(";\n"), Qt::SkipEmptyParts)) {
            const QString trimmed = stmt.trimmed();
            if (trimmed.isEmpty())
                continue;
            if (!exec(db, trimmed, &err)) {
                ok = false;
                break;
            }
        }
        if (ok && m.data)
            ok = m.data(db, &err);
        if (ok) {
            QSqlQuery q(db);
            q.prepare(QStringLiteral("insert into schema_migrations (version, applied_at, checksum) "
                                     "values (?, ?, ?)"));
            q.addBindValue(m.version);
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            q.addBindValue(QString::fromLatin1(
                QCryptographicHash::hash(m.sql.toUtf8(), QCryptographicHash::Sha256).toHex()));
            if (!q.exec()) {
                err = q.lastError().text();
                ok = false;
            }
        }
        if (!ok) {
            db.rollback();
            if (error)
                *error = err;
            return false;
        }
        if (!db.commit()) { // e.g. the disk is full: the later versions need this one
            err = db.lastError().text();
            db.rollback();
            if (error)
                *error = err;
            return false;
        }
    }
    return true;
}

} // namespace panbooru::store
