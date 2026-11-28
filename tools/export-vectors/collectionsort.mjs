// Records collection-sort.ts: sort name parsing and the SQL order fragments.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/collectionsort.mjs
import { importLib, write } from './common.mjs';

const c = await importLib('collection-sort.ts');

const values = [...c.collectionSorts, 'newest', 'Date Added', '', 'Best', null, undefined];
const parse = values.flatMap((value) => [
	{ value: value ?? null, absent: value === undefined, result: c.collectionSort(value) },
	{ value: value ?? null, absent: value === undefined, fallback: 'Newest', result: c.collectionSort(value, 'Newest') }
]);

const order = [];
for (const sort of c.collectionSorts) {
	for (const column of ['saved_items.created_at', 'album_items.added_at']) {
		for (const seed of [0, 7, -3, 12345, 1.5, Number.NaN]) {
			order.push({ sort, column, seed: Number.isNaN(seed) ? null : seed, result: c.collectionOrder(sort, column, seed) });
		}
	}
}
order.push({ sort: 'Random', column: 'x', seedAbsent: true, result: c.collectionOrder('Random', 'x') });

write('collectionsort', 'panbooru/src/lib/collection-sort.ts', { sorts: c.collectionSorts, parse, order });
