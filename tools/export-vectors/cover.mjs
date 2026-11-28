// Records cover-color.ts (border sampling and support selection, on real PNG bytes) and the pure
// input parsing of collections.ts (applied search, cover slots, saved-search type and name).
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/cover.mjs
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';
import { importLib, lib, root, write } from './common.mjs';

const cc = await importLib('server/library/cover-color.ts');
const col = await importLib('server/library/collections.ts');
const sharp = (
	await import(pathToFileURL(join(root, 'panbooru/node_modules/sharp/dist/index.cjs')).href)
).default;

let state = 12345;
const rand = () => {
	state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
	return state / 0x100000000;
};
const byte = () => Math.floor(rand() * 256);

/** Raw pixel buffer with `channels` channels: every pixel random. */
function noise(width, height, channels) {
	const data = Buffer.alloc(width * height * channels);
	for (let i = 0; i < data.length; i++) data[i] = byte();
	return data;
}

/** A `size` square image: solid `border` color with a different interior. */
function framed(width, height, border, inner) {
	const data = Buffer.alloc(width * height * 3);
	const ix = Math.max(1, Math.round(width * 0.08));
	const iy = Math.max(1, Math.round(height * 0.08));
	for (let y = 0; y < height; y++) {
		for (let x = 0; x < width; x++) {
			const edge = y < iy || y >= height - iy || x < ix || x >= width - ix;
			const color = edge ? border : inner;
			data.set(color, (y * width + x) * 3);
		}
	}
	return data;
}

async function png(data, width, height, channels) {
	return sharp(data, { raw: { width, height, channels } })
		.png()
		.toBuffer();
}

const samples = [];
for (const [width, height, channels] of [
	[1, 1, 3],
	[1, 7, 3],
	[9, 1, 3],
	[2, 2, 3],
	[3, 3, 3],
	[4, 11, 3],
	[10, 10, 3],
	[12, 12, 3],
	[13, 29, 3],
	[25, 25, 3],
	[100, 40, 3],
	[37, 64, 3],
	[8, 8, 4],
	[31, 17, 4],
	[16, 16, 1],
	[23, 5, 1]
]) {
	const bytes = await png(noise(width, height, channels), width, height, channels);
	const color = await cc.sampleBorderColor(bytes);
	samples.push({ width, height, channels, png: bytes.toString('base64'), color });
}

function solid(color) {
	return { r: color[0], g: color[1], b: color[2] };
}

async function candidate(id, border, inner = [byte(), byte(), byte()]) {
	const bytes = await png(framed(20, 20, border, inner), 20, 20, 3);
	return { id, bytes };
}

const matchCases = [];
async function addMatch(name, primary, others) {
	const match = await cc.matchCoverColors(
		{ id: primary.id, image: primary.bytes },
		others.map((item) => ({ id: item.id, image: item.bytes }))
	);
	matchCases.push({
		name,
		primary: { id: primary.id, png: primary.bytes.toString('base64') },
		candidates: others.map((item) => ({ id: item.id, png: item.bytes.toString('base64') })),
		supports: match.supports,
		stopped: match.stopped
	});
}

const base = [120, 80, 200];
await addMatch('stops when every support is close', await candidate('p', base), [
	await candidate('a', [121, 80, 200]),
	await candidate('b', [125, 82, 205]),
	await candidate('c', [110, 85, 195]),
	await candidate('d', [0, 0, 0])
]);
await addMatch('keeps updating when a support is far', await candidate('p', base), [
	await candidate('a', [121, 80, 200]),
	await candidate('b', [200, 10, 10]),
	await candidate('c', [10, 200, 10]),
	await candidate('d', [0, 0, 0]),
	await candidate('e', [255, 255, 255])
]);
await addMatch('boundary distance 30 stops', await candidate('p', [100, 100, 100]), [
	await candidate('a', [130, 100, 100]),
	await candidate('b', [100, 130, 100]),
	await candidate('c', [100, 100, 130])
]);
await addMatch('just over 30 keeps going', await candidate('p', [100, 100, 100]), [
	await candidate('a', [131, 100, 100]),
	await candidate('b', [100, 100, 100]),
	await candidate('c', [100, 100, 100])
]);
await addMatch('fewer than four distinct stops', await candidate('p', base), [
	await candidate('a', [0, 0, 0]),
	await candidate('b', [255, 0, 0])
]);
await addMatch('duplicate ids and the primary id are skipped', await candidate('p', base), [
	await candidate('p', [1, 1, 1]),
	await candidate('a', [200, 200, 200]),
	await candidate('a', [121, 80, 200]),
	await candidate('b', [140, 90, 190]),
	await candidate('c', [230, 10, 10])
]);
await addMatch('ties keep input order', await candidate('p', [50, 50, 50]), [
	await candidate('t1', [60, 50, 50]),
	await candidate('t2', [40, 50, 50]),
	await candidate('t3', [50, 60, 50]),
	await candidate('t4', [50, 40, 50]),
	await candidate('t5', [50, 50, 60])
]);
await addMatch('no candidates', await candidate('p', base), []);
await addMatch(
	'noisy images',
	{ id: 'p', bytes: await png(noise(30, 30, 3), 30, 30, 3) },
	await Promise.all(
		['a', 'b', 'c', 'd', 'e', 'f'].map(async (id) => ({
			id,
			bytes: await png(noise(24, 36, 3), 24, 36, 3)
		}))
	)
);

// Input parsing.
const applied = [
	{ query: 'cat' },
	{ query: '  cat  dog ' },
	{ query: '' },
	{ query: 3 },
	{},
	null,
	[],
	'text',
	{ query: 'x'.repeat(2000) },
	{ query: 'x'.repeat(2001) },
	{ query: 'a', rating: ['general'] },
	{ query: 'a', rating: [' Explicit ', 'general', 'GENERAL'] },
	{ query: 'a', rating: ['General', 'Sensitive', 'Questionable', 'Explicit'] },
	{ query: 'a', rating: [] },
	{ query: 'a', rating: 'general' },
	{ query: 'a', rating: null },
	{ query: 'a', rating: ['bogus'] },
	{ query: 'a', rating: [1] },
	{ query: 'a', ratings: ['questionable', 'general'] },
	{ query: 'a', rating: ['general'], ratings: ['explicit'] },
	{ query: 'a', media: ['videos'] },
	{ query: 'a', media: ['Videos', 'images'] },
	{ query: 'a', media: ['animated images', 'IMAGES', 'videos'] },
	{ query: 'a', media: ['gif'] },
	{ query: 'a', sort: 'oldest' },
	{ query: 'a', sort: ' Highest Score ' },
	{ query: 'a', sort: 'random' },
	{ query: 'a', sort: 'Date added' },
	{ query: 'a', sort: 4 },
	{ query: 'a', postedFrom: '2024-02-29', postedTo: '2024-03-01' },
	{ query: 'a', postedFrom: '2023-02-29' },
	{ query: 'a', postedFrom: '2024-05-02', postedTo: '2024-05-01' },
	{ query: 'a', postedFrom: '2024-5-1' },
	{ query: 'a', postedFrom: '' },
	{ query: 'a', postedTo: '2024-12-31' },
	{ query: 'a', postedFrom: 20240101 },
	{ query: 'a', postedFrom: null }
];
const appliedCases = applied.map((body) => ({ body, result: col.readAppliedSearch(body) }));

const slotInputs = [
	['a', 'b', 'c', 'd'],
	['a', null, null, null],
	[null, null, null, null],
	['a', 'a', null, null],
	['a', 'b', 'c'],
	['a', 'b', 'c', 'd', 'e'],
	[{ itemId: 'a' }, { itemId: 'b' }, null, null],
	[{ itemId: null }, 'x', null, null],
	[{ id: 'a' }, null, null, null],
	[' a ', 'b', null, null],
	['a b', null, null, null],
	['a-b_c', '123', null, null],
	['', 'a', null, null],
	[1, 'a', null, null],
	['é', null, null, null],
	['x'.repeat(200), null, null, null],
	['x'.repeat(201), null, null, null],
	'abcd',
	null,
	{}
];
const slotCases = slotInputs.map((input) => ({ input, result: col.parseCoverSlots(input) }));

const typeInputs = [undefined, 'search', 'Artist', ' character ', 'tag', 3, null, ''];
const typeCases = typeInputs.map((value) => ({
	absent: value === undefined,
	value: value === undefined ? null : value,
	result: col.readSavedSearchType(value)
}));
const nameInputs = [undefined, 'Name', '  padded  ', '', '   ', 'x'.repeat(2000), 'x'.repeat(2001), 4, null];
const nameCases = nameInputs.map((value) => ({
	absent: value === undefined,
	value: value === undefined ? null : value,
	result: col.readSavedSearchName(value)
}));
const labels = ['search', 'artist', 'character'].map((type) => ({
	type,
	label: col.bookmarkLabel(type)
}));

void lib;
write(
	'cover',
	['panbooru/src/lib/server/library/cover-color.ts', 'panbooru/src/lib/server/library/collections.ts'],
	{
		borderFraction: cc.borderFraction,
		stopDistance: cc.stopDistance,
		samples,
		matchCases,
		appliedCases,
		slotCases,
		typeCases,
		nameCases,
		labels
	}
);
void solid;
