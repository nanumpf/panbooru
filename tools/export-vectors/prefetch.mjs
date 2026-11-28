// Records prefetch.ts planning: which URLs get warmed, in which order, using stubbed
// `Image`, `fetch` and `localStorage`. Tag-meta fetches are not part of the recorded plan.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/prefetch.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const storage = new Map();
globalThis.localStorage = {
	getItem: (key) => (storage.has(key) ? storage.get(key) : null),
	setItem: (key, value) => void storage.set(key, String(value))
};
let log = [];
globalThis.Image = class {
	set src(url) {
		log.push({ method: 'GET', url });
	}
};
globalThis.fetch = (url, init) => {
	if (init?.method === 'HEAD') log.push({ method: 'HEAD', url });
	return Promise.resolve(new Response('{}', { status: 200 }));
};
const p = await lib('prefetch.ts');

function setStorage(values) {
	storage.clear();
	for (const [key, value] of Object.entries(values)) if (value !== null) storage.set(key, value);
}
function record(run) {
	log = [];
	run();
	return log.slice();
}

// warmMedia: unique bases so the module's warmed-set never suppresses a request.
const media = [];
let n = 0;
for (const base of ['/api/media/ref', '/api/media/ref?x=1', '/api/library/originals/id', '/api/media/ref%20']) {
	for (const kind of [undefined, 'image', 'video']) {
		for (const mediaType of [undefined, '', 'image/gif', 'image/webp; q=1', 'image/jpeg', 'video/mp4']) {
			for (const size of ['sample', 'original']) {
				const unique = `${base}${base.includes('?') ? '&' : '/'}n${++n}`.replace('?x=1/', '?x=1&');
				setStorage({ 'panbooru-viewer-size': size });
				media.push({
					base: unique, kind: kind ?? null, mediaType: mediaType ?? null, viewerSize: size,
					requests: record(() => p.warmMedia(unique, kind, mediaType))
				});
			}
		}
	}
}
// Empty base warms nothing.
media.push({ base: '', kind: null, mediaType: null, viewerSize: 'sample', requests: record(() => p.warmMedia('')) });

const recipes = [['/api/media/a', 'thumb'], ['/api/media/a?x=1', 'sample'], ['', 'display']].map(([base, recipe]) => ({
	base, recipe, result: p.withRecipe(base, recipe)
}));

const bases = [];
for (const post of [
	{ id: 'p1', mediaRef: 'abc' }, { id: 'p2', mediaRef: '' }, { id: 'a b/c', mediaRef: 'x' },
	{ id: "é!*'()~-_.", mediaRef: 'y' }, { id: '42', mediaRef: 'm' }
]) {
	for (const library of [false, true])
		bases.push({ id: post.id, mediaRef: post.mediaRef, library, result: p.mediaBaseFor(post, library) });
}

const offsets = [];
for (const direction of [1, -1, 0, -5, 2.5, 0.1])
	for (const count of [0, 1, 2, 3, 20, 25, -2, 2.4, 2.5, 3.5, 0.4])
		offsets.push({ direction, count, result: p.neighborOffsets(direction, count) });

const preload = [];
for (const raw of [null, '', 'abc', '99', '-2', '5', '2.5', '3.5', '7.4', ' 4 ', '1e1', '0', '20', '21', '-0.4', 'Infinity']) {
	setStorage({ 'panbooru-preload-count': raw });
	preload.push({ raw, result: p.readPreloadCount() });
}
const sizes = [];
for (const raw of [null, 'original', 'sample', 'bogus', '', 'ORIGINAL']) {
	setStorage({ 'panbooru-viewer-size': raw });
	sizes.push({ raw, result: p.readViewerSize() });
}

// neighborPrefetch over a post list (the viewer's current post first, then neighbors).
let serial = 0;
function makePosts(count, kinds) {
	return Array.from({ length: count }, (_, i) => ({
		id: `q${++serial}`, mediaRef: `ref${serial}`, tags: [`tag_${serial}_a`, `tag_${serial}_b`],
		kind: kinds[i % kinds.length].kind, mediaType: kinds[i % kinds.length].mediaType,
		width: 1, height: 1
	}));
}
const plans = [];
const kindSets = [
	[{ kind: 'image', mediaType: 'image/jpeg' }],
	[{ kind: 'image', mediaType: 'image/jpeg' }, { kind: 'video', mediaType: 'video/mp4' }, { kind: 'image', mediaType: 'image/gif' }]
];
for (const kinds of kindSets) {
	for (const [at, direction, preloadCount, library, size] of [
		[3, 1, '3', false, 'sample'], [3, -1, '3', false, 'original'], [0, 1, '2', false, 'sample'],
		[0, -1, '2', false, 'sample'], [5, 1, '5', false, 'sample'], [2, 1, '0', false, 'sample'],
		[2, 1, null, true, 'sample'], [1, -1, '1', false, 'original'], [4, 1, '20', false, 'sample']
	]) {
		const posts = makePosts(6, kinds);
		setStorage({ 'panbooru-preload-count': preloadCount, 'panbooru-viewer-size': size });
		const id = posts[at].id;
		plans.push({
			posts, id, direction, preloadCount, library, viewerSize: size,
			requests: record(() => p.neighborPrefetch(posts, id, direction, library)())
		});
	}
}
{
	// An id that is not in the list: the web client indexes with -1 + offset.
	const posts = makePosts(4, kindSets[0]);
	setStorage({ 'panbooru-preload-count': '2', 'panbooru-viewer-size': 'sample' });
	plans.push({
		posts, id: 'not-there', direction: 1, preloadCount: '2', library: false, viewerSize: 'sample',
		requests: record(() => p.neighborPrefetch(posts, 'not-there', 1, false)())
	});
}

writeVectors('prefetch', 'panbooru/src/lib/prefetch.ts', {
	constants: { preloadKey: p.PRELOAD_KEY, preloadDefault: p.PRELOAD_DEFAULT, preloadMin: p.PRELOAD_MIN, preloadMax: p.PRELOAD_MAX, viewerSizeKey: p.VIEWER_SIZE_KEY },
	media, recipes, bases, offsets, preload, sizes, plans
});
