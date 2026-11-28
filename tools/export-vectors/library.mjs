// Records the legacy library item logic: metadata hash / canonical URL / snapshot (save.ts),
// rating tag compilation (rating-tags.ts), local matching (query.ts), the favorites and album
// searches with item presentation (search.ts, save.ts presentSavedPost) and the SQL sort orders.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/library.mjs
//
// The search scenario builds a temporary legacy database with fixed ids, so results are
// deterministic and compare id-for-id with the native implementation.
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { importLib, plain, write } from './common.mjs';

const save = await importLib('server/library/save.ts');
const query = await importLib('server/library/query.ts');
const rating = await importLib('server/library/rating-tags.ts');
const search = await importLib('server/library/search.ts');
const sort = await importLib('collection-sort.ts');
const dbmod = await importLib('server/db/index.ts');

// ---- hashing -------------------------------------------------------------------------------
const base = {
	source: 'gelbooru',
	remoteId: '100',
	tags: ['b_tag', 'a_tag', '1girl', 'Zed', '_x', 'é', 'z\u{1F600}', '퟿'],
	width: 800,
	height: 600,
	fileUrl: 'https://img4.gelbooru.com/images/ab/cd/abcdef.jpg?x=1#frag'
};
const urls = [
	'https://img4.gelbooru.com/images/ab/cd/abcdef.jpg',
	'https://img4.gelbooru.com/images/ab/cd/abcdef.jpg?x=1&y=2',
	'https://user:pw@img4.gelbooru.com/images/ab/cd/abcdef.jpg#top',
	'HTTPS://IMG4.Gelbooru.COM:443/images/ab/cd/abcdef.jpg',
	'https://img4.gelbooru.com',
	'https://img4.gelbooru.com/images/a b/c%20d/x y.png',
	'https://img4.gelbooru.com/images/ä/ö.png',
	'https://img4.gelbooru.com/images/a/../b/./c.png',
	'https://img4.gelbooru.com/images/a//b.png',
	'https://img4.gelbooru.com/images/%7e/%41.png',
	'https://img4.gelbooru.com/images/{x}/<y>/`z`.png',
	'http://img4.gelbooru.com:80/a.png',
	'https://img4.gelbooru.com:8443/a.png',
	'https://img4.gelbooru.com/a^b|c[d]e\\f/g.png',
	'https://img4.gelbooru.com/a/%2e%2E/b/%2e/c.png',
	'https://img4.gelbooru.com/a/b/..',
	'https://img4.gelbooru.com/a/b/../../../c.png',
	'https://img4.gelbooru.com/q?x=a/b#f/g',
	'https://img4.gelbooru.com?x=1',
	'https://@img4.gelbooru.com/p.png',
	'https://img4.gelbooru.com/%zz/100%/p.png',
	'https://img4.gelbooru.com/a\u00a0b\u3000c.png',
	'  https://img4.gelbooru.com/trim.png  ',
	'https://img4.gelbooru.com./dot.png'
];
const hashes = [];
for (const fileUrl of urls) {
	const metadata = { ...base, fileUrl };
	hashes.push({
		metadata: { ...metadata, previewUrl: fileUrl.replace('abcdef', 'preview') },
		canonical: save.canonicalFileUrl(fileUrl),
		hash: save.metadataHash(metadata)
	});
}
const tagSets = [
	[],
	['solo'],
	['b', 'a', 'B', 'A', 'a_b', 'a-b', 'a:b', 'a(b)', '10', '9', '2', 'ñ', 'ǆ', "hand_on_another&#039;s_stomach"],
	['quote"s', 'back\\slash', 'tab\tchar', 'nl\nchar', '\u007f', ' ', '<>&']
];
for (const tags of tagSets) {
	for (const [width, height] of [
		[0, 0],
		[1920, 1080],
		[1.5, 2.25],
		[1e21, 1e-7]
	]) {
		const metadata = { ...base, tags, width, height, fileUrl: urls[0] };
		hashes.push({
			metadata,
			canonical: save.canonicalFileUrl(metadata.fileUrl),
			hash: save.metadataHash(metadata)
		});
	}
}

// Snapshots: what saveFavorite stores for metadata with optional parts present or absent.
const work = mkdtempSync(join(tmpdir(), 'panbooru-lib-vectors-'));
const db = dbmod.openDatabase(work);
const snapshotCases = [];
const optional = [
	{},
	{ rating: 'general' },
	{ rating: 'explicit', score: 12, fileSize: 1234, postedAt: 1700000000000 },
	{ score: 0, fileSize: 0, postedAt: 0 },
	{ score: Number.NaN, fileSize: -1, postedAt: Number.POSITIVE_INFINITY },
	{ previewUrl: 'https://img4.gelbooru.com/images/ab/cd/abcdef.jpg?x=1' },
	{ previewUrl: 'https://img4.gelbooru.com/thumbnails/ab/cd/thumbnail_abcdef.jpg?y=2' },
	{ previewUrl: '   ' },
	{ previewUrl: 'not a url' },
	{ rating: '', score: -5 }
];
let seq = 0;
for (const extra of optional) {
	const metadata = { ...base, remoteId: String(7000 + seq++), tags: ['z_tag', 'a_tag'], ...extra };
	const result = save.saveFavorite(db, metadata, 1000);
	const row = db.$client
		.prepare(
			`select post_snapshots.snapshot as snapshot, saved_items.metadata_hash as hash
			 from saved_items join post_snapshots on post_snapshots.id = saved_items.snapshot_id
			 where saved_items.id = ?`
		)
		.get(result.itemId);
	snapshotCases.push({
		metadata: plain({ ...metadata, score: Number.isNaN(metadata.score) ? null : metadata.score,
			postedAt: metadata.postedAt === Number.POSITIVE_INFINITY ? null : metadata.postedAt }),
		nonFinite: {
			score: Number.isNaN(metadata.score),
			postedAt: metadata.postedAt === Number.POSITIVE_INFINITY
		},
		snapshot: row.snapshot,
		hash: row.hash,
		original: result.original
	});
}
// Enrichment: a second save of the same post with more fields fills only the blanks.
{
	const first = { ...base, remoteId: '8000', fileUrl: urls[0], tags: ['t'], rating: 'general' };
	const a = save.saveFavorite(db, first, 1000);
	const second = { ...first, rating: 'explicit', score: 9, fileSize: 77, postedAt: 5 };
	const b = save.saveFavorite(db, second, 2000);
	const row = db.$client
		.prepare(
			`select post_snapshots.snapshot as snapshot from saved_items
			 join post_snapshots on post_snapshots.id = saved_items.snapshot_id where saved_items.id = ?`
		)
		.get(a.itemId);
	snapshotCases.push({ enrich: true, first, second, sameItem: a.itemId === b.itemId, snapshot: row.snapshot });
}
db.$client.close();
rmSync(work, { recursive: true, force: true });

// ---- rating tags ---------------------------------------------------------------------------
const ratingSets = [
	[],
	['general'],
	['explicit'],
	['general', 'sensitive'],
	['sensitive', 'general'],
	['general', 'explicit'],
	['questionable', 'explicit'],
	['general', 'sensitive', 'questionable'],
	['sensitive', 'questionable', 'explicit'],
	['general', 'sensitive', 'questionable', 'explicit'],
	['General'],
	['nonsense', 'general'],
	['general', 'general']
];
const ratingCases = ratingSets.map((selected) => ({ selected, result: rating.compileRatingTags(selected) }));

// ---- matchSavedPosts -----------------------------------------------------------------------
const matchPosts = [
	{ tags: ['1girl', 'solo', 'blue_hair'], rating: 'general' },
	{ tags: ['1girl', 'red_hair'], rating: 'sensitive' },
	{ tags: ['2girls', 'blue_hair', 'smile'], rating: 'questionable' },
	{ tags: ['1boy', 'solo'], rating: 'explicit' },
	{ tags: ['solo'], rating: null },
	{ tags: [], rating: '' },
	{ tags: ['Solo', 'a:b', 'x(y)'] }
];
const matchQueries = [
	'', '   ', 'solo', 'solo 1girl', '-solo', 'solo -1girl', '1girl blue_hair', '-', '- solo', '--solo',
	'Solo', 'a:b', 'x(y)', '(solo)', 'solo or 1girl', 'OR', '-or', 'score:>5', '-score:5', 'ID:3',
	'id:3', 'date:2024', 'DATE:2024', '{solo}', 'solo{', 'xscore:5', 'orr', 'o', '  solo   -smile  '
];
const matchRatingSets = [[], ['general'], ['general', 'sensitive'], ['explicit'], ['questionable', 'explicit'],
	['general', 'sensitive', 'questionable', 'explicit'], ['bogus']];
const matchCases = [];
for (const q of matchQueries) {
	for (const ratings of matchRatingSets) {
		const result = query.matchSavedPosts(
			matchPosts.map((post, index) => ({ ...post, index })),
			q,
			ratings
		);
		matchCases.push({
			query: q,
			ratings,
			indexes: result.posts.map((post) => post.index),
			explanation: result.explanation ?? ''
		});
	}
}

// ---- searches over a deterministic library -------------------------------------------------
const dir = mkdtempSync(join(tmpdir(), 'panbooru-lib-vectors-'));
const lib = dbmod.openDatabase(dir);
const sql = lib.$client;
const corpus = [
	// id, remoteId, tags, rating, score, postedAt, file, width, height, fileSize, media state, job error
	['item-a', '100', ['solo', '1girl', 'blue_hair'], 'general', 10, 1700000000000, 'a.jpg', 800, 600, 111, 'ready', null],
	['item-b', '2000', ['solo', '1boy'], 'explicit', -3, 1700000100000, 'b.mp4', 1920, 1080, 222, 'ready', null],
	['item-c', '30', ['1girl', 'smile', 'animated'], 'sensitive', null, null, 'c.gif', 400, 300, null, null, null],
	['item-d', '4', ['solo', 'red_hair', 'hand_on_another&#039;s_stomach'], 'questionable', 10, 1700000300000, 'd.webp', 0, 0, 5, null, 'unavailable'],
	['item-e', '5000', ['2girls', 'blue_hair'], null, 7, 1700000400000, 'e.webm', 100, 100, 1, 'ready', null],
	['item-f', '600', ['solo', 'tagme'], 'general', 0, 1700000500000, 'f.PNG', 640, 480, 0, null, null],
	['item-g', '7', ['solo', 'x(y)', 'Solo'], 'explicit', 99, 1700000600000, 'g.apng', 10, 20, 30, 'ready', null],
	['b-item', '80', ['solo'], 'general', 10, 1700000700000, 'h.mov', 1, 1, 1, null, null]
];
const categories = { solo: 'general', '1girl': 'general', blue_hair: 'general', smile: 'general', animated: 'metadata', tagme: 'metadata' };
let n = 0;
for (const [id, remoteId, tags, ratingValue, score, postedAt, file, width, height, fileSize, mediaState, jobError] of corpus) {
	const metadata = {
		source: 'gelbooru', remoteId, tags, width, height,
		fileUrl: `https://img4.gelbooru.com/images/aa/bb/${file}`,
		...(ratingValue ? { rating: ratingValue } : {}),
		...(score !== null ? { score } : {}),
		...(fileSize !== null ? { fileSize } : {}),
		...(postedAt !== null ? { postedAt } : {})
	};
	const snapshot = JSON.parse(
		(() => {
			const created = save.saveFavorite(lib, metadata, 1000 + n);
			const row = sql.prepare('select post_snapshots.snapshot as s from saved_items join post_snapshots on post_snapshots.id = saved_items.snapshot_id where saved_items.id = ?').get(created.itemId);
			// Re-key to a fixed id so Random order is deterministic.
			sql.pragma('foreign_keys = OFF');
			sql.prepare('update saved_items set id = ? where id = ?').run(id, created.itemId);
			sql.prepare('update post_snapshots set item_id = ? where item_id = ?').run(id, created.itemId);
			sql.prepare('update favorites set item_id = ? where item_id = ?').run(id, created.itemId);
			sql.prepare('update jobs set item_id = ?, dedup_key = ? where item_id = ?').run(id, `original:${id}`, created.itemId);
			sql.pragma('foreign_keys = ON');
			return row.s;
		})()
	);
	void snapshot;
	if (mediaState) {
		sql.prepare('insert into media_objects (id, content_hash, relative_path, mime, byte_size, verified_at, state) values (?, ?, ?, ?, ?, ?, ?)').run(`m-${id}`, `h-${id}`, `media/originals/${id}`, 'image/png', 1, 1, mediaState);
		sql.prepare('update saved_items set media_id = ? where id = ?').run(`m-${id}`, id);
	}
	if (jobError) sql.prepare("update jobs set state = 'failed', error = ? where item_id = ?").run(jobError, id);
	// Distinct favorite times; item order by added time is n.
	sql.prepare('update favorites set favorited_at = ? where item_id = ?').run(5000 + n * 10, id);
	for (const name of tags) {
		const category = categories[name];
		if (category) sql.prepare("insert or ignore into source_tags (source, name, category, fetched_at, count) values ('gelbooru', ?, ?, 1, 0)").run(name, category);
	}
	n += 1;
}
// Albums: album-1 holds items c,a,e,g (added in that order); album-2 is empty.
sql.prepare("insert into albums (id, name, created_at, updated_at) values ('album-1', 'One', 1, 1), ('album-2', 'Two', 2, 2)").run();
[['item-c', 100], ['item-a', 200], ['item-e', 300], ['item-g', 400]].forEach(([id, at]) =>
	sql.prepare('insert into album_items (album_id, item_id, added_at) values (?, ?, ?)').run('album-1', id, at)
);

const searchQueries = ['', 'solo', 'solo 1girl', '-solo', 'blue_hair -2girls', 'x(y)', 'Solo', 'solo or 1girl', 'score:5', 'date:2024', '(solo)', 'hand_on_another&#039;s_stomach'];
const searchRatings = [[], ['general'], ['general', 'sensitive'], ['explicit'], ['questionable', 'explicit'], ['general', 'sensitive', 'questionable', 'explicit']];
const searchCases = [];
const slim = (post) => plain(post);
for (const sortName of sort.collectionSorts) {
	for (const q of searchQueries) {
		for (const ratings of searchRatings) {
			const favorites = search.searchFavorites(lib, q, ratings, sortName);
			searchCases.push({ scope: 'favorites', sort: sortName, query: q, ratings, posts: favorites.posts.map(slim), explanation: favorites.explanation ?? '' });
			const album = search.searchAlbum(lib, 'album-1', q, ratings, sortName);
			searchCases.push({ scope: 'album', albumId: 'album-1', sort: sortName, query: q, ratings, posts: album.posts.map(slim), explanation: album.explanation ?? '' });
		}
	}
}
searchCases.push({ scope: 'album', albumId: 'album-2', sort: 'Date added', query: '', ratings: [], posts: [], explanation: '' });
searchCases.push({ scope: 'album', albumId: 'missing', sort: 'Newest', query: '', ratings: [], posts: [], explanation: '' });

// Suggestions.
const suggestCases = [];
for (const pattern of ['', ' ', 's', 'so', 'SO', '1g', 'blue', 'x(', 'hand', 'zzz', 'a']) {
	suggestCases.push({ scope: 'favorites', pattern, suggestions: search.suggestFavorites(lib, pattern) });
	suggestCases.push({ scope: 'album', albumId: 'album-1', pattern, suggestions: search.suggestAlbum(lib, 'album-1', pattern) });
}

// Orders with seeds: item ids in SQL order, run against the same library.
const orderCases = [];
for (const sortName of sort.collectionSorts) {
	for (const seed of [0, 1, 7, 12345, -9]) {
		for (const scope of ['favorites', 'album']) {
			const timeColumn = scope === 'favorites' ? 'favorites.favorited_at' : 'album_items.added_at';
			const from = scope === 'favorites'
				? `favorites join saved_items on saved_items.id = favorites.item_id join post_snapshots on post_snapshots.id = saved_items.snapshot_id`
				: `album_items join saved_items on saved_items.id = album_items.item_id join post_snapshots on post_snapshots.id = saved_items.snapshot_id where album_items.album_id = 'album-1'`;
			const ids = sql
				.prepare(`select saved_items.id as id from ${from} order by ${sort.collectionOrder(sortName, timeColumn, seed)}`)
				.all()
				.map((row) => row.id);
			orderCases.push({ scope, sort: sortName, seed, ids });
		}
	}
}
sql.close();
rmSync(dir, { recursive: true, force: true });

write(
	'library',
	'panbooru/src/lib/server/library/{save,query,rating-tags,search}.ts, collection-sort.ts',
	{
		hashVersion: 1,
		corpus: corpus.map(([id, remoteId, tags, ratingValue, score, postedAt, file, width, height, fileSize, mediaState, jobError]) => ({
			id, remoteId, tags, rating: ratingValue, score, postedAt, file, width, height, fileSize, mediaState, jobError
		})),
		categories,
		hashes,
		snapshots: snapshotCases,
		ratings: ratingCases,
		matches: { posts: matchPosts, cases: matchCases },
		searches: searchCases,
		suggestions: suggestCases,
		orders: orderCases
	}
);
