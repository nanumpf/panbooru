// Replays navigation scenarios through the original navigation.ts and records every state.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/navigation.mjs
import { importLib, plain, stubUuid, write } from './common.mjs';

const nav = await importLib('navigation.ts');
const resetIds = stubUuid();

const post = (id) => ({ id, width: 10, height: 10, tags: ['t'], mediaRef: `m-${id}` });

const apply = {
	newView: (s, step) => nav.newView(s, step.query, step.background ? { background: true } : {}),
	closeView: (s, step) => nav.closeView(s, step.id),
	replaceTag: (s, step) => nav.replaceTag(s, step.tag),
	appendTag: (s, step) => nav.appendTag(s, step.tag),
	back: (s) => nav.back(s),
	forward: (s) => nav.forward(s),
	openPost: (s, step) => nav.openPost(s, step.postId),
	closeViewer: (s) => nav.closeViewer(s),
	restore: (_s, step) => nav.restoreNavigation({ views: step.views, activeId: step.activeId })
};

/** `steps` may use `{ at: n }` instead of an id: the id of the n-th view at that moment. */
function run(name, steps) {
	resetIds();
	let state = nav.createNavigation();
	const initial = plain(state);
	const recorded = [];
	for (const raw of steps) {
		const step = { ...raw };
		if (step.at !== undefined) {
			step.id = state.views[step.at]?.id ?? 'missing';
			delete step.at;
		}
		const next = apply[step.op](state, step);
		recorded.push({ ...step, same: next === state, state: plain(next) });
		state = next;
	}
	return { name, initial, steps: recorded };
}

resetIds();
const cases = [
	run('start-empty', []),
	run('new-view-and-background', [
		{ op: 'newView', query: 'forest' },
		{ op: 'newView', query: 'water', background: true }
	]),
	run('close-view-leaves-one-empty', [
		{ op: 'newView', query: 'forest' },
		{ op: 'closeView', at: 0 },
		{ op: 'closeView', at: 0 },
		{ op: 'closeView', at: 0 }
	]),
	run('close-inactive-view-keeps-active', [
		{ op: 'newView', query: 'a' },
		{ op: 'newView', query: 'b' },
		{ op: 'closeView', at: 2 }
	]),
	run('close-unknown-id', [{ op: 'newView', query: 'a' }, { op: 'closeView', id: 'nope' }]),
	run('replace-append-back-forward', [
		{ op: 'newView', query: 'forest' },
		{ op: 'replaceTag', tag: 'canopy' },
		{ op: 'replaceTag', tag: 'landscape sunset' },
		{ op: 'back' },
		{ op: 'forward' },
		{ op: 'appendTag', tag: 'night' },
		{ op: 'back' },
		{ op: 'back' },
		{ op: 'back' },
		{ op: 'back' },
		{ op: 'forward' }
	]),
	run('back-and-forward-with-no-history', [{ op: 'back' }, { op: 'forward' }]),
	run('append-to-empty-query', [{ op: 'appendTag', tag: 'solo' }, { op: 'appendTag', tag: ' spaced ' }]),
	run('new-view-clears-future', [
		{ op: 'replaceTag', tag: 'a' },
		{ op: 'replaceTag', tag: 'b' },
		{ op: 'back' },
		{ op: 'newView', query: 'c' },
		{ op: 'forward' },
		{ op: 'back' }
	]),
	run('viewer-open-close', [
		{ op: 'replaceTag', tag: 'forest' },
		{ op: 'openPost', postId: '10' },
		{ op: 'closeViewer' },
		{ op: 'openPost', postId: '11' },
		{ op: 'replaceTag', tag: 'night' }
	]),
	run('background-view-keeps-viewer', [
		{ op: 'openPost', postId: '1' },
		{ op: 'newView', query: 'bg', background: true },
		{ op: 'newView', query: 'bg2', background: true }
	]),
	run('restore-clears-history', [
		{ op: 'replaceTag', tag: 'x' },
		{
			op: 'restore',
			activeId: 'v2',
			views: [
				{
					id: 'v1',
					query: 'one',
					posts: [post('p1')],
					postId: null,
					mode: 'gallery',
					scroll: 5,
					scrollAnchor: { id: 'p1', offset: 3 },
					applied: { query: 'one', rating: ['General'], media: ['Images'], sort: 'Newest' }
				},
				{
					id: 'v2',
					query: 'two',
					posts: [],
					postId: 'p9',
					mode: 'viewer',
					scroll: 0,
					scrollAnchor: null,
					furthest: 4,
					total: 90
				}
			]
		},
		{ op: 'back' },
		{ op: 'replaceTag', tag: 'three' },
		{ op: 'back' }
	]),
	run('restore-unknown-active-falls-back', [
		{
			op: 'restore',
			activeId: 'gone',
			views: [{ id: 'v1', query: 'one', posts: [], postId: null, mode: 'gallery', scroll: 0, scrollAnchor: null }]
		}
	]),
	run('restore-empty-creates-view', [{ op: 'restore', activeId: '', views: [] }])
];

write('navigation', 'panbooru/src/lib/navigation.ts', { cases });
