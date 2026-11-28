// Records the pure math of viewer-morph.ts.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/viewermorph.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const m = await lib('viewer-morph.ts');

const rects = [
	{ left: 100, top: 200, width: 80, height: 120 },
	{ left: 40, top: 60, width: 400, height: 600 },
	{ left: 150, top: 150, width: 100, height: 100 },
	{ left: 100, top: 0, width: 200, height: 400 },
	{ left: 10, top: 20, width: 300, height: 200 },
	{ left: 12.5, top: 33.25, width: 190.75, height: 190 },
	{ left: 0, top: 0, width: 0.5, height: 0 },
	{ left: -20, top: 5, width: 1280, height: 720 },
	{ left: 300, top: 400, width: 250.3, height: 100.1 }
];

const flip = [];
const tile = [];
for (const from of rects) {
	for (const to of rects) {
		flip.push({ from, to, result: m.flipTransform(from, to) });
		for (const radius of [0, 20, 23, 7.5])
			tile.push({ tile: from, display: to, radius, result: m.morphTileState(from, to, radius) });
	}
}
const origin = [];
for (const rect of rects) {
	for (const [left, top, width, height] of [[40, 60, 400, 600], [0, 0, 0, 0], [10.5, 20.5, 333.3, 111.1]])
		origin.push({ origin: rect, placed: { left, top }, size: { width, height }, result: m.morphFromOrigin(rect, { left, top }, { width, height }) });
}
const rest = [0.5, 1, 2, 0.1234].map((scale) => ({ scale, result: m.morphRest(scale) }));
const display = rects.map((rect) => ({ rect, result: m.morphDisplayState(rect) }));

writeVectors('viewermorph', 'panbooru/src/lib/viewer-morph.ts', {
	constants: {
		morphMs: m.MORPH_MS, morphEase: m.MORPH_EASE, backdropEdge: m.BACKDROP_RECIPE_EDGE,
		backdropBlur: m.BACKDROP_RECIPE_BLUR, backdropQuality: m.BACKDROP_RECIPE_QUALITY
	},
	flip, origin, rest, display, tile
});
