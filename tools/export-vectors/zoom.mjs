// Records viewer zoom math from zoom.ts across a grid of images, areas and pointers.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/zoom.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const z = await lib('zoom.ts');

const images = [
	{ width: 4000, height: 3000 },
	{ width: 800, height: 600 },
	{ width: 4000, height: 100 },
	{ width: 1920, height: 500 },
	{ width: 1919, height: 1079 },
	{ width: 64, height: 64 }
];
const areas = [
	{ width: 800, height: 600 },
	{ width: 2000, height: 2000 },
	{ width: 400, height: 300 }
];
const pointers = [
	{ x: 120, y: 80 },
	{ x: 790, y: 590 }
];

const cases = [];
for (const image of images) {
	for (const area of areas) {
		const base = initial(image, area);
		cases.push({ op: 'initialScale', image, area, result: z.initialScale(image, area) });
		cases.push({ op: 'initialZoom', image, area, result: base });
		for (const scale of [base.scale, 0.5, 1, 2, 8])
			cases.push({ op: 'needsOriginal', image, scale, result: z.needsOriginal(image, scale) });
		for (const pointer of pointers) {
			const zoomed = z.wheelZoom(base, image, area, pointer, -400);
			const deep = z.wheelZoom(base, image, area, pointer, -100000);
			cases.push({ op: 'imageCoordinate', image, area, zoom: base, pointer, result: z.imageCoordinate(base, image, area, pointer) });
			cases.push({ op: 'imageCoordinate', image, area, zoom: zoomed, pointer, result: z.imageCoordinate(zoomed, image, area, pointer) });
			for (const zoom of [base, zoomed, deep]) {
				cases.push({ op: 'doubleClickZoom', image, area, zoom, pointer, result: z.doubleClickZoom(zoom, image, area, pointer) });
				for (const deltaY of [-400, -50, 50, 400, -100000, 100000])
					cases.push({ op: 'wheelZoom', image, area, zoom, pointer, deltaY, result: z.wheelZoom(zoom, image, area, pointer, deltaY) });
				for (const scale of [0.1, 1, 3.3, 20])
					cases.push({ op: 'zoomAt', image, area, zoom, pointer, scale, result: z.zoomAt(zoom, image, area, pointer, scale) });
				for (const [dx, dy] of [[0, 0], [30, -20], [9999, 9999], [-9999, 5]])
					cases.push({ op: 'panBy', image, area, zoom, dx, dy, result: z.panBy(zoom, image, area, dx, dy) });
				for (const other of areas)
					cases.push({ op: 'retainZoom', image, area: other, zoom, result: z.retainZoom(zoom, image, other) });
			}
		}
	}
}
// Out-of-range input zoom like the spec's `{ scale: 1, x: 9999, y: 80 }`.
cases.push({ op: 'panBy', image: { width: 4000, height: 100 }, area: { width: 800, height: 600 }, zoom: { scale: 1, x: 9999, y: 80 }, dx: 0, dy: 0, result: z.panBy({ scale: 1, x: 9999, y: 80 }, { width: 4000, height: 100 }, { width: 800, height: 600 }, 0, 0) });

function initial(image, area) {
	return z.initialZoom(image, area);
}

writeVectors('zoom', 'panbooru/src/lib/zoom.ts', {
	constants: { containMinWidth: z.CONTAIN_MIN_WIDTH, containMinHeight: z.CONTAIN_MIN_HEIGHT, maxScale: z.MAX_SCALE },
	cases
});
