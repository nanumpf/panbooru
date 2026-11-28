// Records tasks.ts formatting and state helpers (the network helpers are not ported here).
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/tasks.mjs
import { importLib, plain, write } from './common.mjs';

const t = await importLib('tasks.ts');

const bytes = [0, 1, 999, 1000, 1001, 1500, 9990, 9994, 9995, 10_000, 12_345, 99_949, 99_950, 100_000, 100_500, 999_999, 1_000_000, 2_500_000, 42_000_000, 180_000_000, 999_500_000, 1e9, 3.1e9, 5e12, -5, 0.5, 2.5, 1.005, 1.5e3, 10_050, 10_150];
const formatBytes = bytes.map((value) => ({ value, result: t.formatBytes(value) }));

const counts = [0, 1, 2, 999, 1000, 1234, 12345, 1234567, 98765432, 1e12, 5.5, 1234.5678, 0.0004];
const formatCount = counts.map((value) => ({ value, result: t.formatCount(value) }));

const transfers = [
	null,
	{ loaded: 0, total: 0, bytesPerSecond: 0 },
	{ loaded: 42e6, total: 180e6, bytesPerSecond: 3.1e6 },
	{ loaded: 180e6, total: 180e6, bytesPerSecond: 0 },
	{ loaded: 200e6, total: 180e6, bytesPerSecond: 12 },
	{ loaded: 1, total: 3, bytesPerSecond: 1 },
	{ loaded: 5, total: -1, bytesPerSecond: 5 }
].map((transfer) => ({
	transfer,
	percent: t.transferPercent(transfer),
	detail: transfer ? t.transferDetail(transfer) : null
}));

const base = {
	id: 'i1',
	state: 'queued',
	operation: 'add',
	source: 'query',
	destinationName: 'Birds',
	addedCount: 0,
	examined: null,
	total: null,
	stage: null,
	error: null
};
const imports = [];
for (const state of ['queued', 'leased', 'paused', 'failed', 'succeeded', 'cancelled']) {
	for (const operation of ['add', 'remove']) {
		for (const source of ['query', 'gelbooru-favorites']) {
			for (const stage of [null, 'listing', 'details', 'saving']) {
				for (const [addedCount, examined, total] of [
					[0, null, null],
					[1, null, null],
					[80, null, 900],
					[80, 120, 900],
					[900, 900, 900],
					[5, 0, 0],
					[3, 1000, 900],
					[2, 1, 3],
					[1234, 5000, null],
					[0, 0, 3]
				]) {
					imports.push({ ...base, state, operation, source, stage, addedCount, examined, total });
				}
			}
		}
	}
}
const importCases = imports.map((task) => ({
	task,
	active: t.importActive(task),
	running: t.importRunning(task),
	title: t.importTitle(task),
	visited: t.importVisited(task),
	progress: t.importProgress(task),
	count: t.importCount(task),
	detail: t.importDetail(task),
	short: t.importShort(task),
	state: t.importState(task)
}));

const jobs = ['queued', 'leased', 'retry', 'succeeded', 'failed', 'cancelled', ''].map((state) => ({
	job: { id: 'j', state, progress: 0.5, error: null, itemId: 'x' },
	active: t.jobActive({ state })
}));

const failures = [null, 'source auth required', 'album was not found', 'unavailable', 'verification failed', 'boom'].map((error) => ({
	error,
	import: t.importFailure(error),
	download: t.downloadFailure(error)
}));

const snapshots = [
	{ jobs: [{ id: 'j1', state: 'queued', progress: 0.1, error: null, itemId: 'x' }], transfer: { loaded: 1, total: 2, bytesPerSecond: 3 }, imports: [{ ...base, id: 'i9', total: 4, examined: 2 }] },
	{},
	{ jobs: [], imports: [] },
	{ transfer: null }
].map((data) => ({ data, expected: plain({ jobs: data.jobs ?? [], transfer: data.transfer ?? null, imports: data.imports ?? [] }) }));

write('tasks', 'panbooru/src/lib/tasks.ts', { formatBytes, formatCount, transfers, importCases, jobs, failures, snapshots });
