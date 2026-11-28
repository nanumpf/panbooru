// Records progress.ts results for a spread of views.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/progress.mjs
import { importLib, plain, write } from './common.mjs';

const p = await importLib('progress.ts');

const post = (id) => ({ id, width: 1, height: 1, tags: [], mediaRef: id });
const posts = ['a', 'b', 'c', 'd'].map(post);
const many = Array.from({ length: 40 }, (_, i) => post(`p${i}`));

const views = [
	['viewer-on-third', { posts, postId: 'c', mode: 'viewer' }],
	['gallery-never-counts', { posts, postId: 'c', mode: 'gallery' }],
	['unknown-post', { posts, postId: 'zzz', mode: 'viewer' }],
	['no-post-id', { posts, postId: null, mode: 'viewer' }],
	['empty-post-id', { posts, postId: '', mode: 'viewer' }],
	['furthest-ahead-of-viewer', { posts, postId: 'a', mode: 'viewer', furthest: 3 }],
	['viewer-ahead-of-furthest', { posts, postId: 'd', mode: 'viewer', furthest: 3 }],
	['gallery-keeps-furthest', { posts, postId: 'd', mode: 'gallery', furthest: 3 }],
	['furthest-loaded', { posts, postId: null, mode: 'gallery', furthest: 2 }],
	['furthest-not-loaded', { posts, postId: null, mode: 'gallery', furthest: 9 }],
	['no-progress', { posts, postId: null, mode: 'gallery' }],
	['zero-furthest', { posts, postId: null, mode: 'gallery', furthest: 0 }],
	['known-total', { posts, postId: null, mode: 'gallery', furthest: 1240, total: 18302 }],
	['total-equals-furthest', { posts, postId: null, mode: 'gallery', furthest: 50, total: 50 }],
	['total-below-furthest', { posts, postId: null, mode: 'gallery', furthest: 50, total: 20 }],
	['unknown-total-uses-loaded', { posts: many, postId: null, mode: 'gallery', furthest: 3 }],
	['unknown-total-furthest-beyond-loaded', { posts, postId: null, mode: 'gallery', furthest: 30 }],
	['percent-rounds-down', { posts, postId: null, mode: 'gallery', furthest: 2, total: 3 }],
	['full', { posts, postId: null, mode: 'gallery', furthest: 7, total: 7 }],
	['thousand-separators', { posts, postId: null, mode: 'gallery', furthest: 1234567, total: 98765432 }]
].map(([name, view]) => {
	const progress = p.progressOf(view);
	return {
		name,
		view,
		position: p.positionOf(view),
		advanced: p.advancedFurthest(view),
		furthestPost: plain(p.furthestPost(view)),
		progress: plain(progress),
		text: progress ? plain(p.progressText(progress)) : null
	};
});

write('progress', 'panbooru/src/lib/progress.ts', { cases: views });
