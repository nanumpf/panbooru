// Records the pure album logic of quick-album.svelte.ts and selection.svelte.ts: stored targets,
// the quick-toggle/undo flow against a fake server, and which requests applyAlbumChoice makes.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/quickalbum.mjs
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';
import { importLib, lib, plain, write } from './common.mjs';

let now = 5_000_000;
Date.now = () => now;

let storage = new Map();
Object.defineProperty(globalThis, 'localStorage', {
	configurable: true,
	value: {
		getItem: (key) => storage.get(key) ?? null,
		setItem: (key, value) => void storage.set(key, value)
	}
});

let calls = [];
let members = new Set();
let albums = [];
const json = (body) => new Response(JSON.stringify(body), { status: 200 });
globalThis.fetch = async (input, init) => {
	const method = init?.method ?? 'GET';
	const call = { method, url: input };
	if (init?.body) call.body = JSON.parse(init.body);
	calls.push(call);
	if (input === '/api/library/albums' && method === 'GET') return json({ data: { albums } });
	if (input.startsWith('/api/library/albums/membership')) {
		return json({ data: { memberships: [...members].map((itemId) => ({ albumId: 'a1', itemId })) } });
	}
	if (method === 'POST') {
		members.add(`item-${init?.body ? JSON.parse(init.body).remoteId : 'x'}`);
		return json({});
	}
	if (method === 'DELETE') {
		members.delete(decodeURIComponent(input.split('/').at(-1) ?? ''));
		return json({});
	}
	return new Response(null, { status: 404 });
};

let loads = 0;
async function freshQuickAlbum() {
	loads += 1;
	return import(`${pathToFileURL(join(lib, 'quick-album.svelte.ts')).href}?load=${loads}`);
}
const selection = await importLib('selection.svelte.ts');

// ---- stored targets and the advance flag -----------------------------------------------------
const storedCases = [
	['nothing', null, null],
	['valid', JSON.stringify({ v1: { id: 'a1', name: 'Target' }, v2: { id: 'a2', name: 'Other' } }), '1'],
	['advance-off', null, '0'],
	['advance-garbage-is-on', null, 'off'],
	['not-json', 'nope', null],
	['array', JSON.stringify([{ id: 'a', name: 'b' }]), null],
	['null', 'null', null],
	['bad-entries-dropped', JSON.stringify({ ok: { id: 'a', name: 'b' }, noName: { id: 'a' }, noId: { name: 'x' }, num: { id: 1, name: 'x' }, nul: null, str: 'x', extra: { id: 'e', name: 'f', more: 1 } }), null]
];
const stored = [];
for (const [name, albumsRaw, advanceRaw] of storedCases) {
	storage = new Map();
	if (albumsRaw !== null) storage.set('panbooru-quick-albums', albumsRaw);
	if (advanceRaw !== null) storage.set('panbooru-quick-advance', advanceRaw);
	const q = await freshQuickAlbum();
	let keys = ['v1', 'v2', 'ok', 'noName', 'noId', 'num', 'nul', 'str', 'extra', 'other'];
	stored.push({
		name,
		albums: albumsRaw,
		advance: advanceRaw,
		targets: Object.fromEntries(keys.map((key) => [key, plain(q.quickTarget(key))])),
		quickAdvance: q.quickAdvance()
	});
}

// ---- toggle / undo flows ----------------------------------------------------------------------
const post = { remoteId: '77', tags: ['a'], width: 10, height: 10, mediaRef: 'ref' };
storage = new Map();
const q = await freshQuickAlbum();
const view = 'view-1';

const ops = {
	target: async () => q.setQuickTarget(view, { id: 'a1', name: 'Target' }),
	untarget: async () => q.setQuickTarget(view, null),
	toggle: async () => q.quickToggle(view, post),
	undo: async () => q.undoQuickAdd(),
	albumsGone: async () => void (albums = []),
	albumBack: async () => void (albums = [{ id: 'a1', name: 'Target' }]),
	wait: async (op) => void (now += op.ms)
};
const flowScripts = [
	['keeps-target-per-view', [{ op: 'target' }, { op: 'untarget' }]],
	['no-target-is-noop', [{ op: 'untarget' }, { op: 'toggle' }]],
	['add-then-remove', [{ op: 'target' }, { op: 'toggle' }, { op: 'toggle' }]],
	['undo-last-add-once', [{ op: 'target' }, { op: 'toggle' }, { op: 'undo' }, { op: 'undo' }]],
	['remove-forgets-undo', [{ op: 'target' }, { op: 'toggle' }, { op: 'toggle' }, { op: 'undo' }]],
	['undo-expires-after-60s', [{ op: 'target' }, { op: 'toggle' }, { op: 'wait', ms: 59_999 }, { op: 'wait', ms: 1 }, { op: 'undo' }]],
	['undo-just-before-expiry', [{ op: 'target' }, { op: 'toggle' }, { op: 'wait', ms: 59_999 }, { op: 'undo' }]],
	['disarms-when-album-gone', [{ op: 'target' }, { op: 'albumsGone' }, { op: 'toggle' }, { op: 'toggle' }, { op: 'albumBack' }]],
	['second-add-replaces-undo', [{ op: 'target' }, { op: 'toggle' }, { op: 'toggle' }, { op: 'toggle' }, { op: 'undo' }]]
];
const flows = [];
for (const [name, script] of flowScripts) {
	members = new Set();
	albums = [{ id: 'a1', name: 'Target' }];
	q.setQuickTarget(view, null);
	const steps = [];
	for (const raw of script) {
		calls = [];
		const result = await ops[raw.op](raw);
		steps.push({
			...raw,
			result: result === undefined ? null : result,
			calls: plain(calls),
			hasUndo: q.hasQuickUndo(),
			target: plain(q.quickTarget(view)),
			members: [...members]
		});
	}
	flows.push({ name, post, steps });
}

// ---- applyAlbumChoice request planning -------------------------------------------------------
const local = { remoteId: '', tags: [], width: 5, height: 5, itemId: 'local-1' };
const richer = { remoteId: '90', tags: ['x', 'y'], width: 4, height: 3, mediaRef: 'm', rating: 'General', score: 5, fileSize: 100, postedAt: 12345 };
const plainPost = { remoteId: '91', tags: [], width: 1, height: 1 };
const membershipOf = (albumId, itemId) => ({ albumId, itemId });
const planInputs = [
	['no-posts', 'a1', [], []],
	['all-present-removes-each-row', 'a1', [post, richer], [membershipOf('a1', 'i1'), membershipOf('a1', 'i2')]],
	['all-present-duplicate-rows', 'a1', [post], [membershipOf('a1', 'i1'), membershipOf('a1', 'i1')]],
	['some-missing-adds-all', 'a1', [post, richer], [membershipOf('a1', 'i1')]],
	['none-present-adds', 'a1', [post], []],
	['other-album-rows-ignored', 'a1', [post], [membershipOf('a2', 'i1')]],
	['local-item-payload', 'a1', [local], []],
	['local-item-removal', 'a1', [local], [membershipOf('a1', 'local-1')]],
	['payload-fields', 'a1', [richer, plainPost], []],
	['encoded-ids', 'a b', [post], [membershipOf('a b', 'x/y')]]
];
const plans = [];
for (const [name, albumId, posts, memberships] of planInputs) {
	calls = [];
	const result = await selection.applyAlbumChoice(albumId, posts, memberships);
	plans.push({ name, albumId, posts, memberships, result, calls: plain(calls) });
}

// ---- membership lookups ----------------------------------------------------------------------
const lookupPosts = [post, local, plainPost, { remoteId: '', tags: [], width: 1, height: 1 }, { remoteId: 'a&b=c', tags: [], width: 1, height: 1, mediaRef: 'm' }, { remoteId: '5', itemId: 'it', mediaRef: 'm', tags: [], width: 1, height: 1 }];
const lookups = [];
for (const lookupPost of lookupPosts) {
	calls = [];
	members = new Set();
	albums = [{ id: 'a1', name: 'Target' }];
	await selection.loadAlbumChoices([lookupPost]);
	lookups.push({ post: lookupPost, urls: calls.map((call) => call.url).filter((url) => url.includes('membership')) });
}

write('quickalbum', 'panbooru/src/lib/quick-album.svelte.ts + selection.svelte.ts', {
	undoMs: q.QUICK_UNDO_MS,
	stored,
	flows,
	plans,
	lookups
});
