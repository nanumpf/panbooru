package org.panbooru.store

import java.security.MessageDigest

/** One schema step. [sql] is the exact text of `src/store/migrations.cpp`, leading newline included. */
data class Migration(val version: Int, val sql: String) {
    /** Lowercase SHA-256 hex of [sql] as UTF-8, as the Qt app stores it. */
    val checksum: String =
        MessageDigest.getInstance("SHA-256").digest(sql.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }
}

/**
 * The seven migrations of the Qt app, copied byte for byte (MigrationsTest compares them with the
 * C++ source). Append-only: never edit an entry.
 */
object Migrations {
    val all: List<Migration> = listOf(
        Migration(1, V1),
        Migration(2, V2),
        Migration(3, V3),
        Migration(4, V4),
        Migration(5, V5),
        Migration(6, V6),
        Migration(7, V7),
        Migration(8, V8),
        Migration(9, V9),
    )
    val latest: Int = all.last().version
}

private const val V1 = """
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
"""

private const val V2 = """
ALTER TABLE workspaces ADD COLUMN safe_mode integer not null default 0;
ALTER TABLE albums ADD COLUMN show_in_safe_mode integer not null default 0;
ALTER TABLE saved_searches ADD COLUMN cover_unsafe integer not null default 0;
"""

private const val V3 = """
CREATE TABLE remote_media (
	ref text primary key,
	url text not null,
	seen_at integer not null
);
CREATE INDEX remote_media_seen_at ON remote_media (seen_at);
"""

private const val V4 = """
ALTER TABLE removal_actions ADD COLUMN album text;
"""

private const val V5 = """
CREATE INDEX album_items_item ON album_items (item_id);
CREATE INDEX saved_items_remote ON saved_items (source, remote_id);
CREATE INDEX post_snapshots_item ON post_snapshots (item_id);
CREATE INDEX jobs_item ON jobs (item_id);
CREATE INDEX jobs_queue ON jobs (kind, state);
"""

private const val V6 = """
CREATE TABLE blacklist_lists (
	scope text primary key,
	text text not null
);
ALTER TABLE workspaces ADD COLUMN blacklist_global integer not null default 1;
CREATE TRIGGER workspaces_delete_blacklist AFTER DELETE ON workspaces BEGIN DELETE FROM blacklist_lists WHERE scope = old.id; END;
"""

private const val V7 = """
ALTER TABLE collection_imports ADD COLUMN blacklist text;
"""

private const val V8 = """
CREATE TABLE post_notes (
	item_id text primary key references saved_items(id),
	notes text not null,
	fetched_at integer not null
);
"""

private const val V9 = """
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
"""
