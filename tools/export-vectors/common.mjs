// Shared helpers for the vector exporters. Needs Node 24+ (runs .ts files directly, sync hooks).
// PANBOORU_DIR is the repository root of the server project (the directory that contains
// `panbooru/`). `#lib/...` imports resolve through the web client's package.json "imports".
import { execFileSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { registerHooks } from 'node:module';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
export const root = resolve(process.env.PANBOORU_DIR ?? join(here, '../../../panbooru'));
export const lib = join(root, 'panbooru/src/lib');

export function commit() {
	try {
		return execFileSync('git', ['-C', root, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim();
	} catch {
		return 'unknown';
	}
}

// Svelte runes are compile-time syntax. Outside the compiler `$state(x)` is just `x`, which is
// all the ported logic needs.
registerHooks({
	resolve(specifier, context, nextResolve) {
		if (specifier === '$app/navigation' && globalThis.__appNavigationStub) {
			return { url: pathToFileURL(globalThis.__appNavigationStub).href, shortCircuit: true };
		}
		return nextResolve(specifier, context);
	},
	load(url, context, nextLoad) {
		const result = nextLoad(url, context);
		if (new URL(url).pathname.endsWith('.svelte.ts') && result.source) {
			const text = String(result.source).replace(/\$state(?:<[^()]*>)?\(/g, '(');
			return { ...result, source: text };
		}
		return result;
	}
});

export async function importLib(name) {
	return import(pathToFileURL(join(lib, name)).href);
}

export async function importPackage(name) {
	return import(pathToFileURL(join(root, 'panbooru/node_modules', name, 'index.js')).href);
}

/** Deterministic ids: `crypto.randomUUID()` returns id-1, id-2, ... after this call. */
export function stubUuid() {
	let counter = 0;
	Object.defineProperty(globalThis, 'crypto', {
		configurable: true,
		value: { randomUUID: () => `id-${++counter}` }
	});
	return () => {
		counter = 0;
	};
}

export function write(name, sources, payload) {
	const out = join(here, `../../tests/vectors/${name}.json`);
	mkdirSync(dirname(out), { recursive: true });
	writeFileSync(
		out,
		JSON.stringify({ generatedFrom: sources, sourceCommit: commit(), ...payload }, null, '\t') +
			'\n'
	);
	console.log(`wrote ${out}`);
}

/** JSON round trip: drops `undefined` fields the way the wire format does. */
export function plain(value) {
	return JSON.parse(JSON.stringify(value ?? null));
}
