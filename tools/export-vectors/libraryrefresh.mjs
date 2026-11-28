// Drives library-refresh.ts with scripted /api/library/jobs polls and records when it reloads.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/libraryrefresh.mjs
import { fileURLToPath } from 'node:url';
import { importLib, write } from './common.mjs';

const stub = fileURLToPath(new URL('./stubs/app-navigation.mjs', import.meta.url));
globalThis.__appNavigationStub = stub;
const { counter } = await import(stub);

let tick = null;
let queue = [];
globalThis.window = {
	setInterval: (fn) => {
		tick = fn;
		return 1;
	},
	clearInterval: () => {}
};
globalThis.fetch = async () => {
	const next = queue.shift();
	if (next === 'throw') throw new Error('offline');
	if (next === 'fail') return { ok: false };
	return { ok: true, json: async () => ({ data: next }) };
};

const { refreshWhileBusy } = await importLib('library-refresh.ts');
const settle = () => new Promise((resolve) => setImmediate(resolve));

const job = (id, state) => ({ id, state });
const scenarios = [
	['first-poll-only-seeds', [{ jobs: [job('a', 'queued')], imports: [] }]],
	[
		'state-change-reloads',
		[
			{ jobs: [job('a', 'queued')], imports: [] },
			{ jobs: [job('a', 'leased')], imports: [] },
			{ jobs: [job('a', 'leased')], imports: [] },
			{ jobs: [job('a', 'succeeded')], imports: [] }
		]
	],
	[
		'new-work-does-not-reload',
		[
			{ jobs: [], imports: [] },
			{ jobs: [job('a', 'queued')], imports: [] },
			{ jobs: [job('a', 'queued'), job('b', 'queued')], imports: [] }
		]
	],
	[
		'work-leaving-the-list-reloads',
		[
			{ jobs: [job('a', 'leased')], imports: [job('i', 'leased')] },
			{ jobs: [], imports: [job('i', 'leased')] },
			{ jobs: [], imports: [] }
		]
	],
	[
		'imports-count-too',
		[
			{ jobs: [], imports: [job('i', 'queued')] },
			{ jobs: [], imports: [job('i', 'paused')] }
		]
	],
	[
		'failed-polls-are-skipped',
		[
			{ jobs: [job('a', 'queued')], imports: [] },
			'fail',
			'throw',
			{ jobs: [job('a', 'queued')], imports: [] },
			{ jobs: [job('a', 'leased')], imports: [] }
		]
	],
	[
		'entries-without-id-ignored',
		[
			{ jobs: [{ state: 'queued' }], imports: [] },
			{ jobs: [{ state: 'leased' }], imports: [] },
			{ jobs: [{ id: '', state: 'leased' }, job('z', undefined)], imports: [] },
			{ jobs: [job('z', '')], imports: [] }
		]
	],
	[
		'missing-lists',
		[
			{},
			{ jobs: [job('a', 'queued')] },
			{ imports: [job('a', 'queued')] }
		]
	]
];

const cases = [];
for (const [name, script] of scenarios) {
	counter.invalidated = 0;
	queue = [...script];
	const stop = refreshWhileBusy();
	await settle();
	const steps = [{ poll: script[0], reloads: counter.invalidated }];
	for (const poll of script.slice(1)) {
		const before = counter.invalidated;
		tick();
		await settle();
		steps.push({ poll, reloads: counter.invalidated - before });
	}
	stop();
	cases.push({
		name,
		steps: steps.map((step) => ({
			poll: step.poll === 'fail' || step.poll === 'throw' ? { failure: step.poll } : { data: step.poll },
			reload: step.reloads > 0
		}))
	});
}

write('libraryrefresh', 'panbooru/src/lib/library-refresh.ts', { cases });
