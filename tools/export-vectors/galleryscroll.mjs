// Records scrollGalleryToPost from gallery-scroll.ts against a fake DOM, as the scroll change
// it produces for given row, scroller and toolbar geometry.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/galleryscroll.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
class FakeElement {}
globalThis.HTMLElement = FakeElement;
globalThis.CSS = { escape: (value) => value };
const g = await lib('gallery-scroll.ts');

function run({ scrollerTop, scrollerBottom, toolbarHeight, rowTop, rowBottom, scrollTop }) {
	const row = Object.assign(new FakeElement(), {
		getBoundingClientRect: () => ({ top: rowTop, bottom: rowBottom })
	});
	const tile = { closest: () => row };
	const scroller = {
		scrollTop,
		getBoundingClientRect: () => ({ top: scrollerTop, bottom: scrollerBottom }),
		querySelector: () => tile
	};
	globalThis.document = {
		getElementById: (id) => (id === 'scroll' ? scroller : { offsetHeight: toolbarHeight })
	};
	const found = g.scrollGalleryToPost('p');
	return { found, delta: scroller.scrollTop - scrollTop };
}

const cases = [];
for (const base of [
	{ scrollerTop: 0, scrollerBottom: 800, toolbarHeight: 0 },
	{ scrollerTop: 40, scrollerBottom: 840, toolbarHeight: 64 },
	{ scrollerTop: 100.5, scrollerBottom: 700.25, toolbarHeight: 52 }
]) {
	for (const [rowTop, rowBottom] of [
		[0, 190], [300, 490], [-200, -10], [1000, 1190.5], [350, 541], [331.75, 521.75],
		[500, 600], [700, 890], [409.9, 600.1]
	]) {
		cases.push({ ...base, rowTop, rowBottom, scrollTop: 1234, ...run({ ...base, rowTop, rowBottom, scrollTop: 1234 }) });
	}
}
writeVectors('galleryscroll', 'panbooru/src/lib/gallery-scroll.ts', { cases });
