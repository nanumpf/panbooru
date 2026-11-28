// Records posted-window.ts behavior with a stubbed `fetch`: request body, NDJSON progress and
// result handling, progress fractions, upstream tags and prefetch eligibility.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/postedwindow.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const w = await lib('posted-window.ts');

const progressFields = ['bound', 'bounds', 'index', 'step', 'span', 'startSpan', 'seeded', 'phase'];
const pick = (p) => Object.fromEntries(progressFields.map((k) => [k, p[k] ?? null]));

const fractions = [
	{ bound: 'from', bounds: 2, index: 0, step: 3, span: 1000, startSpan: 1000000, seeded: false },
	{ bound: 'to', bounds: 1, index: 0, step: 9, span: 1, startSpan: 1000000, seeded: true },
	{ bound: 'to', bounds: 1, index: 0, step: 9, span: 0, startSpan: 1000000, seeded: true },
	{ bound: 'from', bounds: 1, index: 0, step: 0, span: 5, startSpan: 1, seeded: false },
	{ bound: 'from', bounds: 1, index: 0, step: 0, span: 5, startSpan: 0, seeded: false },
	{ bound: 'from', bounds: 1, index: 0, step: 0, span: 5000000, startSpan: 1000, seeded: false },
	{ bound: 'from', bounds: 1, index: 0, step: 0, span: 50, startSpan: 1000, seeded: false, phase: 'newest' },
	{ bound: 'from', bounds: 2, index: 1, step: 1, span: 500, startSpan: 1000, seeded: false }
].map((progress) => ({ progress: pick(progress), result: w.boundFraction(progress) }));

const tags = [{}, { fromId: 0 }, { toId: 77 }, { fromId: 12, toId: 99 }].map((window) => ({
	window, result: w.postedWindowTags(window)
}));

// Drive the real fetch walk with a stubbed fetch and record body, progress and result.
function ndjsonResponse(chunks) {
	const encoder = new TextEncoder();
	const stream = new ReadableStream({
		start(controller) {
			for (const chunk of chunks) controller.enqueue(encoder.encode(chunk));
			controller.close();
		}
	});
	return new Response(stream, { status: 200 });
}

const streams = [
	{ name: 'progress-then-done', chunks: ['{"type":"progress","bound":"from","bounds":2,"index":0,"step":1,"span":900,"startSpan":1000,"seeded":false}\n{"type":"done","fromId":10,"toId":20}\n'] },
	{ name: 'split-mid-line', chunks: ['{"type":"progress","bound":"to","bounds":1,"index":0,"step":2,"span":10,"startSpan":100,"seeded":true,"phase":"newest"}\n{"type":"do', 'ne","fromId":5}\n'] },
	{ name: 'no-trailing-newline', chunks: ['{"type":"done","toId":42}'] },
	{ name: 'blank-lines', chunks: ['\n\n{"type":"done"}\n\n   \n'] },
	{ name: 'no-done', chunks: ['{"type":"progress","bound":"from","bounds":1,"index":0,"step":1,"span":5,"startSpan":50,"seeded":false}\n'] },
	{ name: 'malformed-line', chunks: ['{"type":"progress","bound":"from","bounds":1,"index":0,"step":1,"span":5,"startSpan":50,"seeded":false}\nnot json\n{"type":"done","fromId":1}\n'] },
	{ name: 'last-done-wins', chunks: ['{"type":"done","fromId":1,"toId":2}\n{"type":"done","fromId":3}\n'] },
	{ name: 'non-numeric-ids', chunks: ['{"type":"done","fromId":"7","toId":null}\n'] },
	{ name: 'unknown-event', chunks: ['{"type":"ping"}\n{"type":"done","fromId":8,"toId":9}\n'] },
	{ name: 'many-small-chunks', chunks: [...'{"type":"done","fromId":123,"toId":456}\n'] }
];

let lastBody = null;
globalThis.fetch = async (_url, init) => {
	lastBody = init.body;
	return globalThis.__next();
};

const streamCases = [];
let counter = 0;
for (const entry of streams) {
	const range = { from: `2024-01-${String(++counter).padStart(2, '0')}`, to: '2024-02-01' };
	globalThis.__next = () => ndjsonResponse(entry.chunks);
	const progress = [];
	const result = await w.resolvePostedWindow(range, undefined, (p) => progress.push(pick(p)));
	streamCases.push({
		name: entry.name, chunks: entry.chunks, range, body: lastBody, progress, result
	});
}

const bodies = [];
for (const range of [{ from: '2020-01-01', to: '' }, { from: '', to: '2020-02-02' }, { from: '2020-03-01', to: '2020-03-05' }]) {
	globalThis.__next = () => ndjsonResponse(['{"type":"done"}\n']);
	await w.resolvePostedWindow(range);
	bodies.push({ from: range.from, to: range.to, timeZone: 'UTC', body: lastBody });
}

// Prefetch eligibility: does `prefetchPostedWindow` start a lookup?
const prefetch = [];
let fetched = 0;
globalThis.fetch = async () => {
	fetched++;
	return new Response('{"type":"done"}\n', { status: 200 });
};
let n = 0;
const ranges = [
	['', ''], ['2021-01-01', ''], ['', '2021-01-02'], ['2021-02-30', ''], ['', 'junk'],
	['2021-03-05', '2021-03-01'], ['2021-04-01', '2021-04-01'], ['2021-05-01', '2021-06-01'], ['2021-5-1', '']
];
for (const [from, to] of ranges) {
	const before = fetched;
	w.prefetchPostedWindow({ from, to });
	await new Promise((resolve) => setTimeout(resolve, 5));
	prefetch.push({ from, to, result: fetched > before });
	n++;
}

writeVectors('postedwindow', 'panbooru/src/lib/posted-window.ts', {
	fractions, tags, streamCases, bodies, prefetch
});
