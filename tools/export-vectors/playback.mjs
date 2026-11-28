// Records playback.ts: stored volume/mute parsing (with a stubbed localStorage), position
// memory and what gets written.
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/playback.mjs
import { lib, pin, writeVectors } from './_lib.mjs';

pin();
const stored = new Map();
globalThis.localStorage = {
	getItem: (key) => (stored.has(key) ? stored.get(key) : null),
	setItem: (key, value) => void stored.set(key, String(value))
};
const p = await lib('playback.ts');

const preferences = [];
const volumes = [null, '', ' ', '0', '0.5', '1', '2', '-1', 'abc', '0.25', '1e-1', ' 0.3 ', 'Infinity', '0.75x'];
const muteds = [null, '1', '0', 'true', ''];
for (const volume of volumes) {
	for (const muted of muteds) {
		stored.clear();
		if (volume !== null) stored.set('panbooru.volume', volume);
		if (muted !== null) stored.set('panbooru.muted', muted);
		preferences.push({ volume, muted, result: p.readPlaybackPreference() });
	}
}

const writes = [];
for (const [volume, muted] of [[1, false], [0, true], [0.5, false], [0.123456789, true], [0.3, false]]) {
	stored.clear();
	p.writePlaybackPreference(volume, muted);
	writes.push({ volume, muted, volumeText: stored.get('panbooru.volume'), mutedText: stored.get('panbooru.muted') });
}

const positionOps = [
	{ save: ['a', 12.5] }, { saved: 'a' }, { save: ['a', 0] }, { saved: 'a' }, { save: ['a', -3] },
	{ saved: 'a' }, { save: ['b', Number.NaN] }, { saved: 'b' }, { save: ['b', Infinity] }, { saved: 'b' },
	{ save: ['a', 40] }, { saved: 'a' }, { save: ['b', 0.001] }, { saved: 'b' }, { saved: 'missing' }
];
const positions = positionOps.map((op) => {
	if (op.save) {
		p.savePosition(...op.save);
		return { save: [op.save[0], Number.isFinite(op.save[1]) ? op.save[1] : String(op.save[1])] };
	}
	return { saved: op.saved, result: p.savedPosition(op.saved) ?? null };
});

writeVectors('playback', 'panbooru/src/lib/playback.ts', { preferences, writes, positions });
