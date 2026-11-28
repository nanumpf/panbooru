// Replays toast show/pause/resume/dismiss against toast.svelte.ts with a fake clock and fake
// timers, recording the delays it schedules and which toasts are visible.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/toasttimers.mjs
import { importLib, write } from './common.mjs';

let now = 1_000_000;
let nextHandle = 1;
let timers = new Map(); // handle -> { at, fn }
let scheduled = [];
Date.now = () => now;
globalThis.window = {
	setTimeout: (fn, ms) => {
		const handle = nextHandle++;
		timers.set(handle, { at: now + ms, fn });
		scheduled.push(ms);
		return handle;
	},
	clearTimeout: (handle) => {
		timers.delete(handle);
	}
};

const toast = await importLib('toast.svelte.ts');

function advance(ms) {
	const target = now + ms;
	for (;;) {
		const due = [...timers.entries()].filter(([, t]) => t.at <= target).sort((a, b) => a[1].at - b[1].at)[0];
		if (!due) break;
		now = Math.max(now, due[1].at);
		timers.delete(due[0]);
		due[1].fn();
	}
	now = target;
}

const ops = {
	show: (op) => toast.showToast({ id: op.id, message: op.id ?? 'm', duration: op.duration }),
	pause: (op) => toast.pauseToast(op.id),
	resume: (op) => toast.resumeToast(op.id),
	dismiss: (op) => toast.dismissToast(op.id),
	advance: (op) => advance(op.ms)
};

const scenarios = [
	['expires-after-default', [{ op: 'show', id: 'a' }, { op: 'advance', ms: 4499 }, { op: 'advance', ms: 1 }]],
	['custom-duration', [{ op: 'show', id: 'a', duration: 4000 }, { op: 'advance', ms: 3999 }, { op: 'advance', ms: 1 }]],
	['replace-restarts-timer', [{ op: 'show', id: 'a', duration: 1000 }, { op: 'advance', ms: 900 }, { op: 'show', id: 'a', duration: 1000 }, { op: 'advance', ms: 900 }, { op: 'advance', ms: 100 }]],
	[
		'pause-and-resume-with-time-left',
		[
			{ op: 'show', id: 'a', duration: 4500 },
			{ op: 'advance', ms: 1000 },
			{ op: 'pause', id: 'a' },
			{ op: 'advance', ms: 60000 },
			{ op: 'resume', id: 'a' },
			{ op: 'advance', ms: 3499 },
			{ op: 'advance', ms: 1 }
		]
	],
	[
		'resume-gets-minimum-grace',
		[
			{ op: 'show', id: 'a', duration: 4500 },
			{ op: 'advance', ms: 4400 },
			{ op: 'pause', id: 'a' },
			{ op: 'resume', id: 'a' },
			{ op: 'advance', ms: 1499 },
			{ op: 'advance', ms: 1 }
		]
	],
	[
		'overdue-pause-gets-minimum-grace',
		[
			{ op: 'show', id: 'a', duration: 1000 },
			{ op: 'pause', id: 'a' },
			{ op: 'advance', ms: 30 },
			{ op: 'resume', id: 'a' },
			{ op: 'advance', ms: 1500 }
		]
	],
	[
		'double-pause-and-double-resume',
		[
			{ op: 'show', id: 'a', duration: 3000 },
			{ op: 'advance', ms: 500 },
			{ op: 'pause', id: 'a' },
			{ op: 'advance', ms: 700 },
			{ op: 'pause', id: 'a' },
			{ op: 'resume', id: 'a' },
			{ op: 'resume', id: 'a' },
			{ op: 'advance', ms: 2499 },
			{ op: 'advance', ms: 1 }
		]
	],
	[
		'pause-resume-pause-uses-remaining',
		[
			{ op: 'show', id: 'a', duration: 6000 },
			{ op: 'advance', ms: 1000 },
			{ op: 'pause', id: 'a' },
			{ op: 'resume', id: 'a' },
			{ op: 'advance', ms: 2000 },
			{ op: 'pause', id: 'a' },
			{ op: 'resume', id: 'a' },
			{ op: 'advance', ms: 3000 }
		]
	],
	['unknown-ids-are-ignored', [{ op: 'pause', id: 'x' }, { op: 'resume', id: 'x' }, { op: 'dismiss', id: 'x' }]],
	[
		'two-toasts-independent',
		[
			{ op: 'show', id: 'a', duration: 1000 },
			{ op: 'show', id: 'b', duration: 3000 },
			{ op: 'advance', ms: 1000 },
			{ op: 'pause', id: 'b' },
			{ op: 'advance', ms: 5000 },
			{ op: 'dismiss', id: 'b' }
		]
	],
	['dismiss-then-resume', [{ op: 'show', id: 'a' }, { op: 'pause', id: 'a' }, { op: 'dismiss', id: 'a' }, { op: 'resume', id: 'a' }]]
];

const cases = scenarios.map(([name, script]) => {
	for (const item of [...toast.toasts.items]) toast.dismissToast(item.id);
	timers = new Map();
	now = 1_000_000;
	const steps = script.map((op) => {
		scheduled = [];
		ops[op.op](op);
		return { ...op, scheduled: [...scheduled], visible: toast.toasts.items.map((item) => item.id) };
	});
	return { name, defaultDuration: toast.DEFAULT_TOAST_DURATION, steps };
});

write('toasttimers', 'panbooru/src/lib/toast.svelte.ts', { defaultDuration: toast.DEFAULT_TOAST_DURATION, cases });
