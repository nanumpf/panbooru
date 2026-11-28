// Records shortcuts.ts matching for default and stored chords. localStorage is stubbed.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/export-vectors/shortcuts.mjs
import { importLib, write } from './common.mjs';

const s = await importLib('shortcuts.ts');

let stored = null;
Object.defineProperty(globalThis, 'localStorage', {
	configurable: true,
	value: { getItem: () => stored }
});

const ids = ['select-all', 'deselect', 'remove', 'undo', 'dismiss', 'favorite', 'album', 'custom', 'unknown'];
const chord = (key, mod = false, shift = false, alt = false) => ({ key, mod, shift, alt });
const storedCases = [
	['none', null],
	['empty-object', '{}'],
	['not-json', 'not json'],
	['array', '[]'],
	['null-literal', 'null'],
	['custom-favorite', JSON.stringify({ favorite: [chord('f'), chord('F', false, true)] })],
	['empty-list-disables', JSON.stringify({ favorite: [] })],
	['invalid-chord-falls-back', JSON.stringify({ favorite: [chord('f'), { key: 'x' }], album: 'x' })],
	['custom-new-id', JSON.stringify({ custom: [chord('k', true, false, true)] })],
	['multiple-chords', JSON.stringify({ undo: [chord('z', true), chord('y', true, true)] })]
];

const presses = [];
for (const key of ['a', 'A', 'z', 'Z', 'w', 'W', 's', 'f', 'F', 'k', 'y', 'Escape', 'Backspace', 'Enter', 'ArrowLeft']) {
	for (const modifier of [false, true]) {
		for (const shift of [false, true]) {
			for (const alt of [false, true]) presses.push({ key, modifier, shift, alt });
		}
	}
}

const cases = storedCases.map(([name, raw]) => {
	stored = raw;
	const results = [];
	for (const id of ids) {
		const matches = [];
		presses.forEach((press, index) => {
			const event = {
				key: press.key,
				metaKey: press.modifier,
				ctrlKey: false,
				shiftKey: press.shift,
				altKey: press.alt
			};
			if (s.matchesShortcut(event, id)) matches.push(index);
		});
		results.push({ id, matches });
	}
	return { name, stored: raw, results };
});
// Ctrl alone also counts as the modifier.
stored = null;
const ctrlOnly = s.matchesShortcut({ key: 'a', metaKey: false, ctrlKey: true, shiftKey: false, altKey: false }, 'select-all');

write('shortcuts', 'panbooru/src/lib/shortcuts.ts', { ids, presses, cases, ctrlOnly });
