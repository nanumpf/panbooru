// Records tag-meta.ts fetch planning (which names are requested in which batches) by running
// the real cache against a stubbed fetch, plus the viewer's tag grouping from Viewer.svelte.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/tagmeta.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const t = await lib('tag-meta.ts');

// The fetch never resolves: planning (inflight, batching) happens synchronously.
let requested = [];
globalThis.fetch = (_url, init) => {
	requested.push(JSON.parse(init.body).names);
	return new Promise(() => {});
};

const many = (prefix, count) => Array.from({ length: count }, (_, i) => `${prefix}${i}`);
const scenarios = [
	{ name: 'only-uncached', cached: [{ name: 'p1_known', category: 'copyright', count: 3 }], calls: [['p1_known', 'p1_new']] },
	{ name: 'all-cached', cached: [{ name: 'p2_a', category: 'general', count: 1 }], calls: [['p2_a']] },
	{ name: 'overlap-dedupes', cached: [], calls: [['p3_a', 'p3_b'], ['p3_b', 'p3_a']] },
	{ name: 'partial-overlap', cached: [], calls: [['p4_a'], ['p4_a', 'p4_b']] },
	{ name: 'empty-names-skipped', cached: [], calls: [['', 'p5_a', '']] },
	{ name: 'duplicates-in-one-call', cached: [], calls: [['p6_a', 'p6_a', 'p6_b']] },
	{ name: 'batches-of-100', cached: [], calls: [many('p7_', 250)] },
	{ name: 'exactly-100', cached: [], calls: [many('p8_', 100)] },
	{ name: 'batch-then-overlap', cached: [], calls: [many('p9_', 150), many('p9_', 160)] },
	{ name: 'none', cached: [], calls: [[]] }
];
const planning = [];
for (const scenario of scenarios) {
	t.writeTagMeta(scenario.cached);
	requested = [];
	for (const names of scenario.calls) void t.ensureTagMeta(names);
	planning.push({ ...scenario, batches: requested.slice() });
}

const reads = [];
t.writeTagMeta([
	{ name: 'r_hit', category: 'artist', count: 7 },
	{ name: '', category: 'artist', count: 1 }
]);
for (const names of [['r_hit', 'r_miss'], [], ['', 'r_hit'], ['r_miss', '', 'r_other']]) {
	reads.push({ names, read: t.readTagMeta(names), missing: t.missingTagNames(names) });
}

// Viewer.svelte `groupedTags` and `tag.name.replaceAll('_', ' ')`.
const tagGroups = [
	['artist', 'Artist'], ['character', 'Character'], ['copyright', 'Copyright'],
	['metadata', 'Metadata'], ['general', 'General'], ['deprecated', 'Deprecated']
];
function groupTags(names, known) {
	const buckets = {};
	for (const name of names) {
		const raw = known[name]?.category;
		const category = tagGroups.some(([entry]) => entry === raw) ? raw : 'general';
		const countValue = known[name]?.count;
		const count = typeof countValue === 'number' && Number.isFinite(countValue) ? countValue : null;
		(buckets[category] ??= []).push({ name, count });
	}
	return tagGroups.flatMap(([category, label]) => {
		const tags = buckets[category];
		if (!tags?.length) return [];
		tags.sort((a, b) => a.name.localeCompare(b.name));
		return [{ category, label, tags: tags.map((tag) => ({ ...tag, display: tag.name.replaceAll('_', ' ') })) }];
	});
}
const names = [
	'long_hair', 'blue_eyes', '1girl', 'solo', 'hatsune_miku', 'vocaloid', 'artist_a', 'Artist_B',
	'tagme', 'highres', 'a_b', 'ab', 'a-b', 'A', 'a', 'B', '2boys', '10_things', '_leading', 'zebra',
	'Zebra', 'x', 'unknown_tag', 'old_tag', 'weird_category', 'no_meta'
];
const known = {
	long_hair: { category: 'general', count: 1000 },
	blue_eyes: { category: 'general', count: 2000 },
	'1girl': { category: 'general', count: 5000000 },
	solo: { category: 'general', count: 4000000 },
	hatsune_miku: { category: 'character', count: 123456 },
	vocaloid: { category: 'copyright', count: 99999 },
	artist_a: { category: 'artist', count: 12 },
	Artist_B: { category: 'artist', count: 0 },
	tagme: { category: 'metadata', count: 3 },
	highres: { category: 'metadata', count: 8 },
	a_b: { category: 'general', count: Number.NaN },
	ab: { category: 'general', count: 5 },
	'a-b': { category: 'general', count: 6 },
	A: { category: 'general', count: 7 },
	a: { category: 'general', count: 8 },
	B: { category: 'general', count: 9 },
	'2boys': { category: 'general', count: 10 },
	'10_things': { category: 'general', count: 11 },
	_leading: { category: 'general', count: 12 },
	zebra: { category: 'general', count: 13 },
	Zebra: { category: 'general', count: 14 },
	old_tag: { category: 'deprecated', count: 1 },
	weird_category: { category: 'bogus', count: 4 },
	unknown_tag: { category: 'unknown', count: 4 }
};
const grouping = [
	{ name: 'everything', names, known },
	{ name: 'no-meta', names: ['b_tag', 'a_tag', 'c_tag'], known: {} },
	{ name: 'empty', names: [], known: {} },
	{ name: 'duplicates', names: ['x', 'x'], known: { x: { category: 'artist', count: 1 } } }
].map((entry) => ({ ...entry, result: groupTags(entry.names, entry.known) }));

writeVectors('tagmeta', 'panbooru/src/lib/tag-meta.ts, Viewer.svelte (groupedTags)', {
	planning, reads, grouping
});
