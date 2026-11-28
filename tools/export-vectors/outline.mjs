// Records outlineRings from outline.ts.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/outline.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const o = await lib('outline.ts');

const sets = [
	[],
	[{ key: 'favorite', color: o.OUTLINE_COLORS.favorite }],
	[{ key: 'selected', color: o.OUTLINE_COLORS.selected, label: 'Selected' }],
	[
		{ key: 'selected', color: o.OUTLINE_COLORS.selected, label: 'Selected' },
		{ key: 'favorite', color: o.OUTLINE_COLORS.favorite },
		{ key: 'lastViewed', color: o.OUTLINE_COLORS.lastViewed, label: 'Last viewed' }
	],
	Array.from({ length: 6 }, (_, i) => ({ key: `k${i}`, color: '#112233' }))
];
const cases = [];
for (const [width, height] of [[300, 200], [190.5, 190], [30, 30], [12, 40], [0, 0], [123.456, 78.9]]) {
	for (const outlines of sets) {
		cases.push({
			width, height, outlines,
			result: o.outlineRings(width, height, outlines).map((ring) => ({ ...ring, label: ring.label ?? null }))
		});
	}
}
writeVectors('outline', 'panbooru/src/lib/outline.ts', {
	band: o.OUTLINE_BAND, colors: o.OUTLINE_COLORS, cases
});
