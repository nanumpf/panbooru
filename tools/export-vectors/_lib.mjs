// Shared helpers for the vector exporters (not an exporter itself).
//
// `pin()` re-executes the exporter once with a pinned environment (TZ=UTC, en-US locale) so
// the generated vectors do not depend on the machine that regenerates them. Exporters that
// need other zones assign `process.env.TZ` at runtime, which Node honors.
import { execFileSync, spawnSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
export const root = resolve(process.env.PANBOORU_DIR ?? join(here, '../../../panbooru'));

export function pin() {
	if (process.env.PANBOORU_EXPORT_CHILD === '1') return;
	const result = spawnSync(process.execPath, process.argv.slice(1), {
		stdio: 'inherit',
		env: {
			...process.env,
			TZ: 'UTC',
			LC_ALL: 'en_US.UTF-8',
			LANG: 'en_US.UTF-8',
			PANBOORU_EXPORT_CHILD: '1'
		}
	});
	process.exit(result.status ?? 1);
}

/** Imports a module of the web client by its path under `panbooru/src/lib`. `#lib/...` imports
 * inside it resolve through the `imports` map of `panbooru/package.json`. */
export function lib(name) {
	return import(pathToFileURL(join(root, 'panbooru/src/lib', name)).href);
}

function commit() {
	try {
		return execFileSync('git', ['-C', root, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim();
	} catch {
		return 'unknown';
	}
}

export function writeVectors(name, generatedFrom, body) {
	const out = join(here, `../../tests/vectors/${name}.json`);
	mkdirSync(dirname(out), { recursive: true });
	writeFileSync(
		out,
		JSON.stringify({ generatedFrom, sourceCommit: commit(), ...body }, null, '\t') + '\n'
	);
	console.log(`wrote ${out}`);
}

/** Deterministic pseudo-random generator. */
export function lcg(seed) {
	let state = seed >>> 0;
	return () => {
		state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
		return state / 0x100000000;
	};
}
