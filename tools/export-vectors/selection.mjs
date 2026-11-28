// Replays selection scenarios through the original selection.svelte.ts (runes stripped) and
// records the observable state after every operation.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/selection.mjs
import { importLib, plain, write } from './common.mjs';

const sel = await importLib('selection.svelte.ts');
const { clientTimeZone } = await importLib('posted-date.ts');

const plainEvent = { shiftKey: false, metaKey: false, ctrlKey: false };
const shift = { shiftKey: true, metaKey: false, ctrlKey: false };
const meta = { shiftKey: false, metaKey: true, ctrlKey: false };
const ctrl = { shiftKey: false, metaKey: false, ctrlKey: true };
const shiftMeta = { shiftKey: true, metaKey: true, ctrlKey: false };

const ordered = ['a', 'b', 'c', 'd', 'e', 'f'];
const favoritesQuery = {
	source: 'favorites',
	sourceAlbumId: null,
	query: 'landscape',
	rating: ['General', 'Sensitive'],
	media: ['Images'],
	sort: 'Oldest',
	seed: 4
};
const randomQuery = {
	source: 'gelbooru',
	sourceAlbumId: null,
	query: 'sunset',
	rating: ['Explicit'],
	media: ['Images', 'Animated images', 'Videos'],
	sort: 'Random',
	seed: 9
};
const albumQuery = {
	source: 'album',
	sourceAlbumId: 'album-7',
	query: '',
	rating: [],
	media: [],
	sort: 'Date added',
	seed: 0,
	postedFrom: '2024-01-02',
	postedTo: '2024-02-03'
};
const dayQuery = { ...randomQuery, postedFrom: '2024-05-01' };

const ops = {
	exit: (key) => void sel.exitSelection(key),
	deselectAll: (key) => void sel.deselectAll(key),
	selectLoaded: (key, op) => void sel.selectLoaded(key, op.ordered, op.query),
	adoptLoaded: (key, op) => void sel.adoptLoaded(key, op.ordered),
	forgetIds: (key, op) => void sel.forgetIds(key, op.ids),
	click: (key, op) => sel.galleryClick(key, op.id, op.ordered ?? ordered, op.event ?? plainEvent),
	carryDrag: (key, op) => sel.carryDrag(key, op.id, (op.items ?? ordered).map((id) => ({ id })).filter((item) => (op.ordered ?? ordered).includes(item.id))).map((item) => item.id),
	importRequest: (key, op) => sel.importRequest(key, op.action),
	exportRequest: (key, op) => sel.exportRequest(key, op.explicit ?? [])
};

function observe(key, universe) {
	return plain({
		snapshot: sel.selectionSnapshot(key),
		label: sel.selectionLabel(key),
		selected: sel.selectedIds(key, universe),
		probes: universe.map((id) => sel.isSelected(key, id)),
		excluded: sel.excludedIds(key),
		query: sel.selectionQuery(key)
	});
}

function run(name, script, universe = ordered) {
	const key = `scenario-${name}`;
	sel.exitSelection(key);
	const steps = script.map((op) => {
		const result = ops[op.op](key, op);
		return { ...op, result: result === undefined ? null : plain(result), state: observe(key, universe) };
	});
	sel.exitSelection(key);
	return { name, universe, steps };
}

const importAdd = (albumId) => ({ op: 'importRequest', action: { operation: 'add', destination: 'album', albumId } });

const cases = [
	run('plain-click-opens-shift-click-ranges', [
		{ op: 'exit' },
		{ op: 'click', id: 'a' },
		{ op: 'click', id: 'a', event: shift },
		{ op: 'click', id: 'c', event: shift }
	], ['a', 'b', 'c']),
	run('deselect-all-keeps-mode-and-labels-whole-query', [
		{ op: 'selectLoaded', ordered: ['a', 'b', 'c'] },
		{ op: 'deselectAll' },
		{ op: 'exit' }
	], ['a', 'b', 'c']),
	run('whole-query-with-exclusion-and-requests', [
		{ op: 'selectLoaded', ordered: ['a', 'b'], query: favoritesQuery },
		{ op: 'click', id: 'b', ordered: ['a', 'b', 'c'], event: plainEvent },
		{ op: 'adoptLoaded', ordered: ['a', 'b', 'c'] },
		{ op: 'importRequest', action: { operation: 'remove', destination: 'favorite' } },
		{ op: 'exportRequest', explicit: ['a', 'c'] },
		importAdd(undefined),
		{ op: 'selectLoaded', ordered: ['a'], query: randomQuery },
		importAdd('album-1'),
		{ op: 'exportRequest', explicit: [] },
		{ op: 'deselectAll' },
		{ op: 'importRequest', action: { operation: 'add', destination: 'favorite' } },
		{ op: 'exportRequest', explicit: ['a'] },
		{ op: 'exportRequest', explicit: [] }
	], ['a', 'b', 'c']),
	run('request-bodies-carry-days-and-album-source', [
		{ op: 'selectLoaded', ordered: ['a'], query: albumQuery },
		importAdd('target'),
		{ op: 'exportRequest', explicit: [] },
		{ op: 'selectLoaded', ordered: ['a'], query: dayQuery },
		{ op: 'importRequest', action: { operation: 'add', destination: 'favorite' } }
	]),
	run('whole-query-without-descriptor-has-no-requests', [
		{ op: 'selectLoaded', ordered: ['a', 'b'] },
		{ op: 'importRequest', action: { operation: 'add', destination: 'favorite' } },
		{ op: 'exportRequest', explicit: ['a'] }
	]),
	run('modifier-click-starts-selection', [
		{ op: 'click', id: 'b', event: meta },
		{ op: 'click', id: 'd', event: ctrl },
		{ op: 'click', id: 'b', event: ctrl },
		{ op: 'click', id: 'e', event: plainEvent },
		{ op: 'exit' },
		{ op: 'click', id: 'e', event: ctrl }
	]),
	run('shift-range-forwards-and-backwards', [
		{ op: 'click', id: 'b', event: shift },
		{ op: 'click', id: 'e', event: shift },
		{ op: 'click', id: 'c', event: shift },
		{ op: 'click', id: 'a', event: shift },
		{ op: 'click', id: 'f', event: shiftMeta }
	]),
	run('shift-click-on-selected-deselects-the-rest-of-range', [
		{ op: 'selectLoaded', ordered: ordered, query: favoritesQuery },
		{ op: 'click', id: 'b', event: plainEvent },
		{ op: 'click', id: 'e', event: shift },
		{ op: 'click', id: 'c', event: shift }
	]),
	run('shift-click-id-not-in-ordered', [
		{ op: 'click', id: 'a', event: shift },
		{ op: 'click', id: 'zzz', event: shift },
		{ op: 'click', id: 'c', ordered: ['c', 'd'], event: shift }
	]),
	run('anchor-forgotten-when-removed', [
		{ op: 'click', id: 'a', event: shift },
		{ op: 'click', id: 'c', event: shift },
		{ op: 'forgetIds', ids: ['c'] },
		{ op: 'click', id: 'e', event: shift }
	]),
	run('forget-last-id-exits-unless-whole-query', [
		{ op: 'click', id: 'a', event: shift },
		{ op: 'forgetIds', ids: ['a'] },
		{ op: 'selectLoaded', ordered: ['a'], query: favoritesQuery },
		{ op: 'forgetIds', ids: ['a'] },
		{ op: 'selectLoaded', ordered: ['a'] },
		{ op: 'forgetIds', ids: ['a'] }
	]),
	run('forget-ids-clears-exclusions', [
		{ op: 'selectLoaded', ordered: ['a', 'b', 'c'], query: favoritesQuery },
		{ op: 'click', id: 'b', ordered: ['a', 'b', 'c'] },
		{ op: 'click', id: 'a', ordered: ['a', 'b', 'c'] },
		{ op: 'forgetIds', ids: ['a', 'zzz'] },
		{ op: 'forgetIds', ids: [] }
	], ['a', 'b', 'c']),
	run('exclusions-keep-insertion-order', [
		{ op: 'selectLoaded', ordered: ['a', 'b', 'c', 'd', 'e'], query: favoritesQuery },
		{ op: 'click', id: 'd' },
		{ op: 'click', id: 'b' },
		{ op: 'click', id: 'e' },
		{ op: 'click', id: 'b' },
		{ op: 'click', id: 'a' },
		{ op: 'click', id: 'b' }
	]),
	run('adopt-loaded-skips-excluded-and-ignores-explicit', [
		{ op: 'adoptLoaded', ordered: ['a'] },
		{ op: 'click', id: 'a', event: shift },
		{ op: 'adoptLoaded', ordered: ['b'] },
		{ op: 'selectLoaded', ordered: ['a'], query: favoritesQuery },
		{ op: 'click', id: 'c', ordered: ['a', 'c'], event: shift },
		{ op: 'click', id: 'c' },
		{ op: 'adoptLoaded', ordered: ['b', 'c', 'd'] }
	]),
	run('carry-drag', [
		{ op: 'carryDrag', id: 'b' },
		{ op: 'click', id: 'b', event: shift },
		{ op: 'click', id: 'd', event: shift },
		{ op: 'carryDrag', id: 'c' },
		{ op: 'carryDrag', id: 'f' },
		{ op: 'carryDrag', id: 'zzz' },
		{ op: 'exit' },
		{ op: 'carryDrag', id: 'c' }
	]),
	run('select-loaded-empty', [{ op: 'selectLoaded', ordered: [], query: favoritesQuery }, { op: 'click', id: 'a', event: shift }]),
	run('label-counts', [
		{ op: 'click', id: 'a', event: shift },
		{ op: 'click', id: 'b', event: ctrl },
		{ op: 'deselectAll' },
		{ op: 'selectLoaded', ordered: ['a', 'b', 'c'], query: favoritesQuery },
		{ op: 'click', id: 'a' },
		{ op: 'click', id: 'a' }
	], ['a', 'b', 'c'])
];

write('selection', 'panbooru/src/lib/selection.svelte.ts', {
	timeZone: clientTimeZone() ?? '',
	cases
});
