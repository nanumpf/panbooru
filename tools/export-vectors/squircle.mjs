// Records `squirclePath`, `favoriteOutline` and `selectionOutline` from justify.ts.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/squircle.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const { squirclePath, favoriteOutline, selectionOutline, squircleRadius } = await lib('justify.ts');

const sizes = [
	[300, 200],
	[100.5, 80.25],
	[40, 30],
	[10, 10],
	[0, 0],
	[46, 46],
	[200, 400],
	[123.456, 78.9],
	[-5, 20]
];
const cases = [];
for (const [width, height] of sizes) {
	for (const radius of [undefined, 0, 5, 23, 40.5, -3]) {
		for (const [ox, oy] of [[0, 0], [2, 2], [0.333, 7.777]]) {
			cases.push({
				op: 'squirclePath',
				width, height, radius: radius ?? null, ox, oy,
				result: squirclePath(width, height, radius, ox, oy)
			});
		}
	}
	cases.push({ op: 'favoriteOutline', width, height, result: favoriteOutline(width, height) });
	cases.push({ op: 'selectionOutline', width, height, stroke: null, result: selectionOutline(width, height) });
	cases.push({ op: 'selectionOutline', width, height, stroke: 5, result: selectionOutline(width, height, 5) });
}
writeVectors('squircle', 'panbooru/src/lib/justify.ts', { squircleRadius, cases });
