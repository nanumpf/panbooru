// Records checkpoint sanitizing, patching and restoring through the original workspace.ts.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/workspace.mjs
import { importLib, plain, stubUuid, write } from './common.mjs';

const nav = await importLib('navigation.ts');
const ws = await importLib('workspace.ts');
const resetIds = stubUuid();

function memoryStore() {
	const items = new Map();
	return {
		getItem: (key) => items.get(key) ?? null,
		setItem: (key, value) => void items.set(key, value)
	};
}

const forest = {
	id: 'forest',
	query: 'forest',
	sort: 'Oldest',
	posts: [
		{
			id: 'post-9',
			width: 800,
			height: 600,
			tags: ['forest'],
			mediaRef: 'media-9',
			kind: 'video',
			currentTime: 14.2,
			videoPosition: 14.2
		}
	],
	postId: 'post-9',
	mode: 'viewer',
	scroll: 640,
	scrollAnchor: { id: 'post-3', offset: 12 },
	applied: { query: 'forest', rating: ['General'], media: ['Images'], sort: 'Oldest' },
	zoom: { scale: 2.5, x: 40, y: -18 },
	pan: { x: 40, y: -18 },
	videoPosition: 14.2,
	playbackPosition: 14.2
};

const water = {
	id: 'water',
	query: 'water',
	sort: 'Highest score',
	posts: [],
	postId: null,
	mode: 'gallery',
	scroll: 20,
	scrollAnchor: { id: 'post-1', offset: 4 },
	applied: { query: 'water', rating: ['Sensitive'], media: ['Videos'], sort: 'Highest score' }
};

const birds = {
	id: 'album-birds',
	query: 'birds',
	sort: 'Oldest',
	scroll: 80,
	scrollAnchor: { id: 'bird-1', offset: 6 },
	postId: 'bird-1',
	mode: 'viewer',
	zoom: { scale: 3, x: 1, y: 2 },
	pan: { x: 1, y: 2 },
	videoPosition: 9
};

const cats = {
	id: 'album-cats',
	query: 'cats',
	sort: 'Newest',
	scroll: 0,
	scrollAnchor: null,
	postId: null,
	mode: 'gallery'
};

const fullPost = (id, extra = {}) => ({
	id,
	width: 100,
	height: 50,
	tags: ['water'],
	mediaRef: `media-${id}`,
	...extra
});

// ---- sanitize: saveCheckpoint(draft) -------------------------------------------------------
const drafts = [
	['empty-draft', { views: [], activeId: '' }],
	[
		'furthest-and-total',
		{
			views: [
				{ ...water, furthest: 1240, total: 18302 },
				{ ...forest, furthest: -3, total: 1.5 }
			],
			activeId: 'water'
		}
	],
	[
		'zero-and-string-counts',
		{ views: [{ ...water, furthest: 0, total: '9' }, { ...forest, furthest: 2.0, total: 7 }], activeId: 'forest' }
	],
	[
		'views-albums-closed',
		{
			views: [water, forest],
			activeId: 'forest',
			temporaryAlbums: [birds, cats],
			closed: [{ kind: 'album', id: 'album-closed', query: 'moss', sort: 'Oldest', scroll: 15 }]
		}
	],
	[
		'active-id-unknown-falls-back',
		{ views: [water, forest], activeId: 'nope' }
	],
	['active-id-not-a-string', { views: [water], activeId: 7 }],
	[
		'random-seed',
		{
			views: [
				{
					...water,
					applied: { query: 'water', rating: ['Sensitive'], media: ['Videos'], sort: 'Random', seed: 4242 }
				}
			],
			activeId: 'water'
		}
	],
	[
		'posted-days-and-ids',
		{
			views: [
				{
					...water,
					applied: {
						query: 'water',
						rating: ['Sensitive'],
						media: ['Videos'],
						sort: 'Newest',
						postedFrom: '2024-01-02',
						postedTo: '2024-02-03',
						fromId: 100,
						toId: 250
					}
				},
				forest
			],
			activeId: 'water'
		}
	],
	[
		'invalid-posted-days-and-ids',
		{
			views: [
				{
					...water,
					applied: {
						query: 'water',
						rating: [],
						media: [],
						sort: 'Newest',
						postedFrom: '2024-02-30',
						postedTo: '2024-2-3',
						fromId: -1,
						toId: 1.5,
						seed: 'x'
					}
				},
				{
					...water,
					id: 'old-year',
					applied: { query: 'q', rating: [], media: [], sort: 'Newest', postedFrom: '0050-01-01', postedTo: '2024-02-29' }
				},
				{
					...water,
					id: 'leap-failure',
					applied: { query: 'q', rating: [], media: [], sort: 'Newest', postedFrom: '2023-02-29', postedTo: '1999-12-31' }
				}
			],
			activeId: 'water'
		}
	],
	[
		'applied-missing-or-malformed',
		{
			views: [
				{ id: 'a', query: 'a', applied: { query: 'a', sort: 'Newest' } },
				{ id: 'b', query: 'b', applied: { query: 'b', rating: ['x', 1], media: [], sort: 'Newest' } },
				{ id: 'c', query: 'c', sort: 'Random', applied: { query: 'c', rating: [], media: [], sort: 'Oldest' } },
				{ id: 'd', query: 'd' }
			],
			activeId: 'd'
		}
	],
	[
		'views-with-bad-entries',
		{
			views: [null, 5, 'x', { id: 1, query: 'x' }, { id: 'ok', query: 'ok' }, { id: 'noquery' }, [], water],
			activeId: ''
		}
	],
	[
		'posts-sanitized',
		{
			views: [
				{
					id: 'v',
					query: 'v',
					posts: [
						fullPost('1', { rating: 'General', score: 42, fileSize: 2048, postedAt: 1734170444000, kind: 'image', mediaType: 'image/png' }),
						fullPost('2', { rating: '', score: 'x', fileSize: -1, postedAt: 'y', kind: 'gif', mediaType: 5 }),
						fullPost('3', { remoteId: '77', addedAt: 12, extra: true }),
						{ id: '4', width: 1, height: 1, tags: ['a', 3], mediaRef: 'm' },
						{ id: '5', width: '1', height: 1, tags: [], mediaRef: 'm' },
						{ id: 6, width: 1, height: 1, tags: [], mediaRef: 'm' },
						{ id: '7', width: 1, height: 1, tags: [] },
						null,
						'post',
						fullPost('8', { fileSize: 0, score: 0, postedAt: 0, kind: 'video' })
					]
				}
			],
			activeId: 'v'
		}
	],
	[
		'scroll-and-anchor-fallbacks',
		{
			views: [
				{ id: 'a', query: 'a', scroll: 'x', scrollAnchor: { id: 'p' } },
				{ id: 'b', query: 'b', scroll: 12.5, scrollAnchor: { id: 5, offset: 3 } },
				{ id: 'c', query: 'c', scrollAnchor: 'p', mode: 'other', postId: 3 }
			],
			activeId: 'a'
		}
	],
	[
		'albums-sanitized',
		{
			views: [],
			activeId: '',
			temporaryAlbums: [
				birds,
				{ id: '' },
				{ id: 5 },
				null,
				{ id: 'bare' },
				{ id: 'odd', query: 4, sort: 7, scroll: 'x', scrollAnchor: { id: 'z', offset: 'n' }, postId: 9, mode: 'zzz' }
			]
		}
	],
	[
		'closed-sanitized',
		{
			views: [],
			activeId: '',
			closed: [
				{ kind: 'view', view: water },
				{ kind: 'view', view: { id: 1 } },
				{ kind: 'view' },
				{ kind: 'album', ...birds },
				{ kind: 'album', id: '' },
				{ kind: 'other', id: 'x' },
				null,
				7
			]
		}
	],
	[
		'closed-limit-30',
		{
			views: [],
			activeId: '',
			closed: Array.from({ length: 35 }, (_, i) =>
				i % 2 ? { kind: 'album', id: `a${i}`, query: `q${i}` } : { kind: 'view', view: { id: `v${i}`, query: `q${i}` } }
			)
		}
	],
	[
		'leaves-zoom-pan-video-out',
		{
			views: [forest, water],
			activeId: 'forest',
			temporaryAlbums: [{ id: 'album-birds', query: 'birds', sort: 'Oldest', scroll: 80, postId: 'bird-1', mode: 'viewer', zoom: { scale: 3 }, pan: { x: 1 }, videoPosition: 9, playbackPosition: 9, currentTime: 9 }]
		}
	]
].map(([name, draft]) => ({
	name,
	draft,
	expected: plain(ws.saveCheckpoint(memoryStore(), draft))
}));

// ---- parse: parseCheckpoint(value) / readCheckpoint(raw) ------------------------------------
const base = { version: 1, views: [water], activeId: 'water', temporaryAlbums: [], closed: [] };
const parseInputs = [
	['not-an-object', 5],
	['null', null],
	['array', []],
	['string', 'x'],
	['empty-object', {}],
	['wrong-types', { views: 'x', activeId: 3, temporaryAlbums: {}, closed: 'y' }],
	['no-version', { views: [water], activeId: 'water' }],
	['version-2', { ...base, version: 2 }],
	['version-1', base],
	['full', { ...base, views: [water, forest], activeId: 'forest', temporaryAlbums: [birds], closed: [{ kind: 'album', ...cats }] }]
].map(([name, value]) => {
	const store = memoryStore();
	store.setItem('panbooru-workspace', JSON.stringify(value));
	return {
		name,
		value,
		parsed: plain(ws.parseCheckpoint(value)),
		read: plain(ws.readCheckpoint(store))
	};
});

// ---- from live views: checkpointFromViews -> save -> explorationViews -> restoreNavigation ---
const live = (id, query, extra = {}) => ({
	id,
	query,
	posts: [],
	postId: null,
	mode: 'gallery',
	scroll: 0,
	scrollAnchor: null,
	...extra
});
const liveCases = [
	[
		'posts-cache-score-size',
		[
			live('water', 'water', {
				posts: [
					{ id: 'post-1', width: 100, height: 50, tags: ['water'], mediaRef: 'media-1', score: 42, fileSize: 2048, postedAt: 1734170444000, remoteId: '1', addedAt: 99, rating: 'General', kind: 'video', mediaType: 'video/mp4' },
					{ id: 'post-2', width: 1, height: 1, tags: [], mediaRef: 'm2', rating: '', kind: 'image', score: Number.NaN, fileSize: -4 }
				],
				postId: 'post-1',
				mode: 'viewer'
			})
		],
		'water'
	],
	[
		'progress-counts',
		[live('a', 'a', { furthest: 5, total: 100 }), live('b', 'b', { furthest: 0, total: 0 }), live('c', 'c', { furthest: 2.5 })],
		'b'
	],
	[
		'applied-sort-drives-checkpoint-sort',
		[
			live('a', 'a', { applied: { query: 'a', rating: ['General'], media: ['Images'], sort: 'Random', seed: 7, postedFrom: '2024-01-01', fromId: 3 } }),
			live('b', 'b')
		],
		'a'
	],
	['unknown-active', [live('a', 'a')], 'zzz']
].map(([name, views, activeId]) => {
	const store = memoryStore();
	const draft = ws.checkpointFromViews(views, activeId);
	const saved = ws.saveCheckpoint(store, draft);
	const restored = nav.restoreNavigation({ views: ws.explorationViews(saved.views), activeId: saved.activeId });
	return {
		name,
		views: plain(views),
		activeId,
		checkpoint: plain(saved),
		explorationViews: plain(ws.explorationViews(saved.views)),
		restored: plain(restored)
	};
});

// ---- patch / retain / temporaryAlbum ---------------------------------------------------------
function withStore(draft) {
	const store = memoryStore();
	ws.saveCheckpoint(store, draft);
	return store;
}
const seed = { views: [forest], activeId: 'forest', temporaryAlbums: [{ id: 'album-birds', query: 'birds', sort: 'Oldest', scroll: 80, postId: 'bird-1', mode: 'viewer' }], closed: [{ kind: 'album', ...cats }] };
const patches = [
	['patch-views-keeps-albums', seed, { views: [water], activeId: 'water' }],
	['patch-albums-only', seed, { temporaryAlbums: [cats] }],
	['patch-closed-only', seed, { closed: [] }],
	['patch-empty-active-id', seed, { activeId: '' }],
	['patch-null-keeps-current', seed, { views: null, activeId: null }],
	['patch-nothing', seed, {}],
	['patch-on-empty-store', null, { views: [water], activeId: 'water' }]
].map(([name, initial, patch]) => {
	const store = initial ? withStore(initial) : memoryStore();
	const result = ws.patchCheckpoint(store, patch);
	return { name, initial, patch, expected: plain(result) };
});

const retains = [
	['retain-reorders-and-blanks', seed, ['album-cats', 'album-birds']],
	['retain-drops-unlisted', seed, []],
	['retain-on-empty-store', null, ['x', 'y']]
].map(([name, initial, ids]) => {
	const store = initial ? withStore(initial) : memoryStore();
	ws.retainTemporaryAlbums(store, ids);
	return { name, initial, ids, expected: plain(ws.readCheckpoint(store)) };
});

const lookups = ['album-birds', 'missing'].map((id) => ({
	id,
	initial: seed,
	expected: plain(ws.temporaryAlbum(withStore(seed), id))
}));

write('workspace', 'panbooru/src/lib/workspace.ts', {
	empty: plain(ws.emptyCheckpoint()),
	drafts,
	parseInputs,
	liveCases,
	patches,
	retains,
	lookups
});
