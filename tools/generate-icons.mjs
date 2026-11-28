// Writes one SVG per icon name from the web client's Lucide nodes (ISC licensed, see
// src/app/icons/LICENSE). Strokes are white so the Icon component can tint them.
//
//   PANBOORU_DIR=/path/to/panbooru node tools/generate-icons.mjs
//
// Needs Node 23.6+ (imports the .ts source directly).
import { mkdirSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(process.env.PANBOORU_DIR ?? join(here, '../../panbooru'));
const source = join(root, 'panbooru/src/lib/icons/paths.ts');
const { iconNames, iconNodes } = await import(pathToFileURL(source).href);

const out = join(here, '../src/app/icons');
mkdirSync(out, { recursive: true });

const esc = (v) => String(v).replaceAll('&', '&amp;').replaceAll('"', '&quot;').replaceAll('<', '&lt;');

for (const name of iconNames) {
	const body = iconNodes[name]
		.map(([tag, attrs]) => `\t<${tag} ${Object.entries(attrs).map(([k, v]) => `${k}="${esc(v)}"`).join(' ')}/>`)
		.join('\n');
	const svg =
		'<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" ' +
		'stroke="#ffffff" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">\n' +
		body +
		'\n</svg>\n';
	writeFileSync(join(out, `${name}.svg`), svg);
}
console.log(`wrote ${iconNames.length} icons to ${out}`);
