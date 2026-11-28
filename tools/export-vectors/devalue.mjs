// Records npm `devalue.stringify` output for plain JSON data. The C++ encoder must produce the
// same bytes for `exact` cases and an equivalent document for `roundTrip` cases.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/devalue.mjs
import { importPackage, write } from './common.mjs';

const devalue = await importPackage('devalue');

// Keys are in sorted order and not integer-like: C++ iterates QJsonObject keys sorted, JavaScript
// iterates insertion order, so these produce byte-identical output.
const exact = [
	['null', null],
	['true', true],
	['string', 'hello'],
	['integer', 42],
	['float', 1.5],
	['tiny', -1e-7],
	['huge', 1e21],
	['big-integer', 123456789012],
	['empty-array', []],
	['empty-object', {}],
	['flat-array', [1, 'x', null, true]],
	['repeated-primitives', { a: 1, b: 1, c: 'x', d: 'x', e: null, f: null, g: true, h: true }],
	['equal-objects-not-shared', { a: {}, b: {}, c: [], d: [] }],
	['nested', { a: [1, 2, { b: 'deep' }], c: { d: [[], [[]]] } }],
	['strings-escapes', ['a"b', 'back\\slash', 'line\nfeed', 'tab\t', '<script>', '  ', 'bell\u0007', 'é€😀', '']],
	['repeated-keys-and-values', { id: 'id', mode: 'gallery', query: 'id', sort: 'gallery' }],
	[
		'checkpoint',
		{
			activeId: 'forest',
			closed: [],
			temporaryAlbums: [
				{ id: 'album-birds', mode: 'viewer', postId: 'bird-1', query: 'birds', scroll: 80, scrollAnchor: { id: 'bird-1', offset: 6 }, sort: 'Oldest' }
			],
			version: 1,
			views: [
				{
					applied: { media: ['Images'], query: 'forest', rating: ['General'], sort: 'Oldest' },
					id: 'forest',
					mode: 'viewer',
					postId: 'post-9',
					posts: [{ height: 600, id: 'post-9', mediaRef: 'media-9', tags: ['forest'], width: 800 }],
					query: 'forest',
					scroll: 640,
					scrollAnchor: { id: 'post-3', offset: 12 },
					sort: 'Oldest'
				}
			]
		}
	]
].map(([name, value]) => ({
	name,
	value,
	encoded: devalue.stringify(value)
}));

// Unsorted keys: C++ writes them sorted, so only the decoded value is compared.
const roundTrip = [
	['unsorted-keys', { zeta: 1, alpha: [1, 2], mid: { y: 1, x: 2 } }],
	['integer-like-keys', { 10: 'a', 2: 'b', k: 'c' }],
	['unicode-keys', { 'é': 1, 'a b': 2, '"q"': 3 }],
	['deep', { a: { b: { c: { d: { e: [1, [2, [3]]] } } } } }],
	['many-repeats', Array.from({ length: 50 }, (_, i) => ({ n: i % 5, s: `s${i % 3}` }))]
].map(([name, value]) => ({ name, value, encoded: devalue.stringify(value) }));

write('devalue', 'devalue@' + JSON.parse((await import('node:fs')).readFileSync(new URL('../../../panbooru/panbooru/node_modules/devalue/package.json', import.meta.url))).version, { exact, roundTrip });
