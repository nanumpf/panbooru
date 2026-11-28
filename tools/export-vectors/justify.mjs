// Runs the original TypeScript `justifyRows` and records inputs and outputs as JSON.
// The C++ port must reproduce these results. Regenerate only when the TS logic is meant to change.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/justify.mjs
//
// Needs Node 23.6+ (runs .ts files directly). PANBOORU_DIR is the repository root of the server
// project (the directory that contains `panbooru/` and `plan/`).
import { execFileSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(process.env.PANBOORU_DIR ?? join(here, '../../../panbooru'));
const source = join(root, 'panbooru/src/lib/justify.ts');
const { justifyRows, thumbnailGap } = await import(pathToFileURL(source).href);

function commit() {
	try {
		return execFileSync('git', ['-C', root, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim();
	} catch {
		return 'unknown';
	}
}

// Deterministic pseudo-random generator so regenerated files only change when the logic changes.
function lcg(seed) {
	let state = seed >>> 0;
	return () => {
		state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
		return state / 0x100000000;
	};
}

function randomItems(count, seed) {
	const next = lcg(seed);
	return Array.from({ length: count }, (_, index) => ({
		id: `p${index}`,
		width: 200 + Math.floor(next() * 3800),
		height: 200 + Math.floor(next() * 3800)
	}));
}

const specItems = [
	{ id: 'a', width: 200, height: 100 },
	{ id: 'b', width: 100, height: 100 },
	{ id: 'c', width: 300, height: 100 },
	{ id: 'd', width: 50, height: 100 }
];

const inputs = [
	{ name: 'spec-example', containerWidth: 400, targetHeight: 100, items: specItems },
	{ name: 'empty', containerWidth: 800, targetHeight: 180, items: [] },
	{
		name: 'single-item',
		containerWidth: 800,
		targetHeight: 180,
		items: [{ id: 'only', width: 1000, height: 500 }]
	},
	{
		name: 'zero-height-clamped',
		containerWidth: 600,
		targetHeight: 120,
		items: [
			{ id: 'z', width: 300, height: 0 },
			{ id: 'y', width: 100, height: 100 }
		]
	},
	{
		name: 'wide-then-narrow',
		containerWidth: 1000,
		targetHeight: 150,
		items: [
			{ id: 'w', width: 4000, height: 1000 },
			{ id: 'n', width: 500, height: 2000 },
			{ id: 'm', width: 1000, height: 1000 }
		]
	},
	{ name: 'random-60-narrow', containerWidth: 640, targetHeight: 140, items: randomItems(60, 1) },
	{ name: 'random-200-wide', containerWidth: 1920, targetHeight: 220, items: randomItems(200, 2) },
	{ name: 'random-40-small-target', containerWidth: 900, targetHeight: 60, items: randomItems(40, 3) }
];

const cases = inputs.map((input) => ({
	...input,
	rows: justifyRows(input.items, input.containerWidth, input.targetHeight).map((row) =>
		row.map(({ id, width, height }) => ({ id, width, height }))
	)
}));

const out = join(here, '../../tests/vectors/justify.json');
mkdirSync(dirname(out), { recursive: true });
writeFileSync(
	out,
	JSON.stringify(
		{
			generatedFrom: 'panbooru/src/lib/justify.ts',
			sourceCommit: commit(),
			gap: thumbnailGap,
			cases
		},
		null,
		'\t'
	) + '\n'
);
console.log(`wrote ${cases.length} cases to ${out}`);
